#!/usr/bin/env python3
"""A4/T1 门禁：CDN 节点测试回调的跨线程生命周期（**接收端与取消接口**）。

退出顺序是 delete mainWindow → 之后才在网络线程 delete NetworkStack，
中间窗口里网络线程仍可能触发 done。本门禁只守这两处，缺一不可：

1. 接收端：CdnSettingsController::testNodes 的 done 回调不裸捕获 this，
   必须用 QPointer<CdnSettingsController> 双重判空并经 invokeMethod 排回所属线程；
2. 发送端：窗口析构先转发控制器 cancelTest()，控制器析构再经组合根注入的
   canceller 投递 cancelCdnTests()，NetworkStack 提供 cancelCdnTests() 窄接口。
   （评审 #11 把 CDN 编排从 MainWindow 移到 CdnSettingsController，门禁随之更新。）

覆盖范围（评审第 12 条要求写明，避免"已保证"的错觉）：
  * 本脚本覆盖 MainWindow 接收端 + cancelCdnTests() 调用/声明/注入；
  * **不覆盖** Prober 的在途 socket 生命周期（socket 父对象、cancel/析构撤销、
    doneOne 裸 this、Controller 阻塞式 waitFor*、代次校验）——那部分由
    check_cdn_lifetime_deep.py 守，两者都在 scripts/gates.txt 中登记，
    CI 会同时运行；只看本脚本通过不能推断 Prober 侧安全。

Run:  python scripts/check_cdn_callback_lifetime.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    mw = strip_comments((root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8"))
    mw_h = strip_comments((root / "include/app/shell/mainwindow.h").read_text(encoding="utf-8"))
    ctrl = strip_comments((root / "src/app/controllers/cdnsettingscontroller.cpp").read_text(encoding="utf-8"))
    ctrl_h = strip_comments((root / "include/app/controllers/cdnsettingscontroller.h").read_text(encoding="utf-8"))
    stack = strip_comments((root / "src/net/networkstack.cpp").read_text(encoding="utf-8"))
    stack_h = strip_comments((root / "include/net/networkstack.h").read_text(encoding="utf-8"))
    main_cpp = strip_comments((root / "src/app/main.cpp").read_text(encoding="utf-8"))

    problems: list[str] = []

    # 接收端（评审 #11 已移到 CdnSettingsController::testNodes）：
    # done 回调不得裸捕获 this，须用 QPointer<CdnSettingsController> 双重判空。
    m = re.search(r"void CdnSettingsController::testNodes\([^)]*\)\s*\{([\s\S]{0,900}?)\n\}", ctrl)
    if m is None:
        problems.append("cdnsettingscontroller.cpp: 找不到 CdnSettingsController::testNodes 回调")
    else:
        body = m.group(1)
        if "QPointer<CdnSettingsController>" not in body:
            problems.append("cdnsettingscontroller.cpp: CDN 测试回调须用 QPointer<CdnSettingsController> 捕获 self")
        if "m_tester(ipText" not in body:
            problems.append("cdnsettingscontroller.cpp: CDN 测试回调应调用 m_tester(ipText, ...)")
        done = re.search(r"m_tester\(ipText,\s*\[([^\]]*)\]", body)
        if done is None:
            problems.append("cdnsettingscontroller.cpp: m_tester 的 done lambda 捕获列表缺失")
        elif re.search(r"(?<!\w)this(?!\w)", done.group(1)):
            problems.append("cdnsettingscontroller.cpp: done lambda 不得裸捕获 this（须用 QPointer self）")
        # F21：两种合法方案——
        #   (a) 旧方案：invokeMethod(self.data(), ...) + 网络侧/界面侧两道判空；
        #   (b) 新方案（更稳）：invokeMethod(qApp, ...) 以应用对象为 context，QObject
        #       析构时 Qt 自动丢弃排队事件，避免 self 判空与 self.data() 之间的 TOCTOU，
        #       只需界面侧一道判空。
        uses_qapp_context = re.search(r"invokeMethod\(\s*qApp\s*,", body) is not None
        if uses_qapp_context:
            if "if (!self" not in body:
                problems.append("cdnsettingscontroller.cpp: qApp context 方案仍需界面侧 QPointer 判空")
        elif body.count("if (!self") < 2:
            problems.append("cdnsettingscontroller.cpp: 旧 self.data() 方案需网络侧与界面侧两道判空")
        if "Qt::QueuedConnection" not in body:
            problems.append("cdnsettingscontroller.cpp: done 须经 invokeMethod 排回界面线程")

    # 发送端：控制器接口 + 析构调用 + 窗口析构转发 + 组合根注入 + NetworkStack 实现。
    if "setTestCanceller" not in ctrl_h:
        problems.append("cdnsettingscontroller.h: 缺少 setTestCanceller() 注入接口")
    ctrl_dtor = re.search(r"CdnSettingsController::~CdnSettingsController\(\)\s*\{([\s\S]{0,400}?)\}", ctrl)
    if ctrl_dtor is None or "cancelTest()" not in ctrl_dtor.group(1):
        problems.append("cdnsettingscontroller.cpp: 控制器析构须先调用 cancelTest()")
    if "setCdnTestCanceller" not in mw_h:
        problems.append("mainwindow.h: 缺少 setCdnTestCanceller() 注入接口")
    dtor = re.search(r"MainWindow::~MainWindow\(\)\s*\{([\s\S]{0,400}?)\}", mw)
    if dtor is None or "m_cdnController->cancelTest()" not in dtor.group(1):
        problems.append("mainwindow.cpp: 析构函数须先转发 m_cdnController->cancelTest()")
    if "setCdnTestCanceller" not in main_cpp:
        problems.append("main.cpp: 组合根须注入取消接口")
    if "cancelCdnTests" not in stack_h:
        problems.append("networkstack.h: 缺少 cancelCdnTests() 声明")
    impl = re.search(r"void NetworkStack::cancelCdnTests\(\)\s*\{([\s\S]{0,500}?)\n\}", stack)
    if impl is None:
        problems.append("networkstack.cpp: 缺少 cancelCdnTests() 实现")
    elif "m_cdnTestProber->cancel()" not in impl.group(1):
        problems.append("networkstack.cpp: cancelCdnTests() 须调用 m_cdnTestProber->cancel()")

    if problems:
        print("CDN_CALLBACK_LIFETIME VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: CDN 测试回调具备 QPointer 双重判空 + 析构期取消接口")
    return 0


if __name__ == "__main__":
    sys.exit(main())
