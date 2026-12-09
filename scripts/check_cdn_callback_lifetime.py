#!/usr/bin/env python3
"""A4/T1 门禁：CDN 节点测试回调的跨线程生命周期。

退出顺序是 delete mainWindow → 之后才在网络线程 delete NetworkStack，
中间窗口里网络线程仍可能触发 done。修复要求两处同时到位，缺一不可：

1. 接收端：mainwindow.cpp 的 cdnTestRequested lambda 不裸捕获 this，
   必须用 QPointer<MainWindow> + QPointer<SettingDialog> 双重判空；
2. 发送端：窗口析构先经 executor 投递 cancelCdnTests() 清掉网络侧回调，
   NetworkStack 提供 cancelCdnTests() 窄接口。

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
    stack = strip_comments((root / "src/net/networkstack.cpp").read_text(encoding="utf-8"))
    stack_h = strip_comments((root / "include/net/networkstack.h").read_text(encoding="utf-8"))
    main_cpp = strip_comments((root / "src/app/main.cpp").read_text(encoding="utf-8"))

    problems: list[str] = []

    # 接收端：cdnTestRequested 的 done 回调不得裸捕获 this。
    m = re.search(r"cdnTestRequested.*?\[this\]\s*\(const QString &ipText\)([\s\S]{0,900})", mw)
    if m is None:
        problems.append("mainwindow.cpp: 找不到 cdnTestRequested 回调")
    else:
        body = m.group(1)
        if "QPointer<MainWindow>" not in body:
            problems.append("mainwindow.cpp: CDN 测试回调必须用 QPointer<MainWindow> 捕获 self")
        if "m_cdnTester(ipText" not in body:
            problems.append("mainwindow.cpp: CDN 测试回调应调用 m_cdnTester(ipText, ...)")
        # done lambda 里不得出现裸 this（QPointer 捕获后应为 self）。
        done = re.search(r"m_cdnTester\(ipText,\s*\[([^\]]*)\]", body)
        if done is None:
            problems.append("mainwindow.cpp: m_cdnTester 的 done lambda 捕获列表缺失")
        elif re.search(r"(?<!\w)this(?!\w)", done.group(1)):
            problems.append("mainwindow.cpp: done lambda 不得裸捕获 this（须用 QPointer self）")

    # 接收端 QPointer 双重判空：InvokeMethod 前后各一次。
    if mw.count("if (!self") < 2:
        problems.append("mainwindow.cpp: QPointer self 需要网络线程侧与界面线程侧两道判空")

    # 发送端：MainWindow 接口 + 析构调用 + 组合根注入 + NetworkStack 实现。
    if "setCdnTestCanceller" not in mw_h:
        problems.append("mainwindow.h: 缺少 setCdnTestCanceller() 注入接口")
    dtor = re.search(r"MainWindow::~MainWindow\(\)\s*\{([\s\S]{0,400}?)\}", mw)
    if dtor is None or "m_cdnTestCanceller" not in dtor.group(1):
        problems.append("mainwindow.cpp: 析构函数须先调用 m_cdnTestCanceller()")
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
