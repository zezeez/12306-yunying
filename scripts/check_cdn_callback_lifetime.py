#!/usr/bin/env python3
"""A4/T1 门禁：CDN 节点测试回调的跨线程生命周期（**接收端与取消接口**）。

退出顺序是 delete mainWindow → 之后才在网络线程 delete NetworkStack，
中间窗口里网络线程仍可能触发 done。本门禁只守这两处，缺一不可：

1. 接收端：CdnSettingsController::testNodes 的 done 回调用 std::shared_ptr<
   std::atomic<bool>> 存活令牌判活并经 invokeMethod 排回界面线程（禁用 QPointer——
   其副本会在网络线程构造/析构，争用 QObject guard 链表）；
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
    main_cpp = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))

    problems: list[str] = []

    # 接收端（评审 #11 已移到 CdnSettingsController::testNodes）：
    # done 回调排回界面线程时，必须用线程安全的存活令牌判活后再解引用 this。
    # 不再接受 QPointer：QPointer 指向界面线程对象，其副本却在网络线程被构造/析构，
    # 会与界面线程的析构争用 QObject guard 链表（数据竞争 / 漏置空 → 悬空 emit）。
    # 正确做法是 std::shared_ptr<std::atomic<bool>> 存活令牌（跨线程引用计数原子安全），
    # 析构首行 store(false)，界面线程执行 emit 前 load 判活（与析构同线程天然串行）。
    m = re.search(r"void CdnSettingsController::testNodes\([^)]*\)\s*\{([\s\S]{0,1200}?)\n\}", ctrl)
    if m is None:
        problems.append("cdnsettingscontroller.cpp: 找不到 CdnSettingsController::testNodes 回调")
    else:
        body = m.group(1)
        if "m_tester(ipText" not in body:
            problems.append("cdnsettingscontroller.cpp: CDN 测试回调应调用 m_tester(ipText, ...)")
        # 存活令牌守卫（取代旧 QPointer 双重判空）。
        if "std::shared_ptr<std::atomic<bool>>" not in body:
            problems.append("cdnsettingscontroller.cpp: CDN 测试回调须用 std::shared_ptr<std::atomic<bool>> 存活令牌判活")
        if re.search(r"(?<!\w)this(?!\w)", body) and "load(std::memory_order" not in body and "->load(" not in body:
            problems.append("cdnsettingscontroller.cpp: 捕获 this 的跨线程回调必须在 emit 前 load 存活令牌判活")
        # 明确禁止退回 QPointer 跨线程搬运。
        if "QPointer<CdnSettingsController>" in body:
            problems.append("cdnsettingscontroller.cpp: 禁用 QPointer<CdnSettingsController> 跨线程守卫（副本在工作线程构造/析构会争用 guard 链表），改用存活令牌")
        if not re.search(r"invokeMethod\(\s*qApp\s*,", body):
            problems.append("cdnsettingscontroller.cpp: done 回调应以 qApp 为 context 排回界面线程")
        if "Qt::QueuedConnection" not in body:
            problems.append("cdnsettingscontroller.cpp: done 须经 invokeMethod 排回界面线程")
    # 控制器头声明存活令牌成员，析构首行置 false。
    if "std::shared_ptr<std::atomic<bool>>" not in ctrl_h:
        problems.append("cdnsettingscontroller.h: 缺少存活令牌成员 std::shared_ptr<std::atomic<bool>>")

    # 发送端：控制器接口 + 析构调用 + 窗口析构转发 + 组合根注入 + NetworkStack 实现。
    if "setTestCanceller" not in ctrl_h:
        problems.append("cdnsettingscontroller.h: 缺少 setTestCanceller() 注入接口")
    ctrl_dtor = re.search(r"CdnSettingsController::~CdnSettingsController\(\)\s*\{([\s\S]{0,400}?)\}", ctrl)
    if ctrl_dtor is None or "cancelTest()" not in ctrl_dtor.group(1):
        problems.append("cdnsettingscontroller.cpp: 控制器析构须先调用 cancelTest()")
    if ctrl_dtor is None or "store(false" not in ctrl_dtor.group(1):
        problems.append("cdnsettingscontroller.cpp: 控制器析构首行须置存活令牌 store(false)")
    if "setCdnTestCanceller" not in mw_h:
        problems.append("mainwindow.h: 缺少 setCdnTestCanceller() 注入接口")
    dtor = re.search(r"MainWindow::~MainWindow\(\)\s*\{([\s\S]{0,400}?)\}", mw)
    if dtor is None or "m_cdnController->cancelTest()" not in dtor.group(1):
        problems.append("mainwindow.cpp: 析构函数须先转发 m_cdnController->cancelTest()")
    if "setCdnTestCanceller" not in main_cpp:
        problems.append("appruntime.cpp: 组合根须注入取消接口")
    if "cancelCdnTests" not in stack_h:
        problems.append("networkstack.h: 缺少 cancelCdnTests() 声明")
    impl = re.search(r"void NetworkStack::cancelCdnTests\(\)\s*\{([\s\S]{0,500}?)\n\}", stack)
    if impl is None:
        problems.append("networkstack.cpp: 缺少 cancelCdnTests() 实现")
    elif "m_cdnCoordinator->cancelTests()" not in impl.group(1):
        problems.append("networkstack.cpp: cancelCdnTests() 须委托 ConfigCoordinator")
    coord = strip_comments((root / "src/net/cdn/configcoordinator.cpp").read_text(encoding="utf-8"))
    cancel_impl = re.search(r"void ConfigCoordinator::cancelTests\(\)\s*\{([\s\S]{0,500}?)\n\}", coord)
    if cancel_impl is None or "m_testProber->cancel()" not in cancel_impl.group(1):
        problems.append("configcoordinator.cpp: cancelTests() 须调用 m_testProber->cancel()")

    if problems:
        print("CDN_CALLBACK_LIFETIME VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: CDN 测试回调具备存活令牌判活 + 析构期取消接口")
    return 0


if __name__ == "__main__":
    sys.exit(main())
