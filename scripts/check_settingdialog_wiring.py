#!/usr/bin/env python3
"""守住 R2-H3：SettingDialog 拿到的 NotificationService 必须非空。

2026-12-14 第二轮评审 H3 的根因：MainWindow 构造函数里 createDockWidget()
（其中 new SettingDialog(m_notifications, ...) 并把指针转给 7 个设置页）
在 m_notifications = new NotificationService(...) 之前执行，导致 7 个页面
永久持有 nullptr。微信"测试"按钮直接 m_notifications->sendWxNotify() 崩溃，
邮件测试与 wireServiceEvents() 静默失效。这类顺序错误编译器与运行期测试
都无感知，故用静态门禁把构造顺序与非空契约变成可检事实。

检查三件事（去掉注释后匹配，避免注释里的旧顺序/示例干扰）：
  1. mainwindow.cpp：m_notifications = new ... 出现在 createDockWidget(); 调用之前；
  2. createDockWidget() 里 SettingDialog 用 m_notifications 构造；
  3. settingdialog.cpp：构造函数有 Q_ASSERT(m_notifications != nullptr)，
     setUp() 有空指针 guard（release 下 Q_ASSERT 被裁掉的第二道防线）。

用法：python scripts/check_settingdialog_wiring.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    out: list[str] = []
    i, n = 0, len(text)
    in_line = in_block = False
    quote = ""
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_line:
            if c == "\n":
                in_line = False
                out.append(c)
            i += 1
            continue
        if in_block:
            if c == "*" and nxt == "/":
                in_block = False
                i += 2
                continue
            if c == "\n":
                out.append(c)
            i += 1
            continue
        if quote:
            if c == "\\":
                i += 2
                continue
            if c == quote:
                quote = ""
            i += 1
            continue
        if c == "/" and nxt == "/":
            in_line = True
            i += 2
            continue
        if c == "/" and nxt == "*":
            in_block = True
            i += 2
            continue
        if c in ('"', "'"):
            quote = c
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def check_text(mainwindow: str, settingdialog: str) -> list[str]:
    """输入为已去注释的源码，返回违规说明列表。"""
    problems: list[str] = []

    creates = [m.start() for m in re.finditer(
        r"m_notifications\s*=\s*new\b", mainwindow)]
    calls = [m.start() for m in re.finditer(
        r"\bcreateDockWidget\s*\(\s*\)\s*;", mainwindow)]
    if not creates:
        problems.append("mainwindow.cpp: 缺少 m_notifications = new ... 的构造")
    if not calls:
        problems.append("mainwindow.cpp: 缺少 createDockWidget(); 调用")
    if creates and calls and min(creates) > min(calls):
        problems.append(
            "mainwindow.cpp: m_notifications 的构造晚于 createDockWidget() 调用，"
            "SettingDialog 会拿到 nullptr（R2-H3 根因）")

    if not re.search(
        r"new\s+SettingDialog\s*\(\s*m_notifications\b", mainwindow):
        problems.append(
            "mainwindow.cpp: SettingDialog 必须用 m_notifications 构造")

    if not re.search(
        r"Q_ASSERT\s*\(\s*m_notifications\s*!=\s*nullptr\s*\)", settingdialog):
        problems.append("settingdialog.cpp: 构造函数缺少 m_notifications 非空断言")
    if not re.search(
        r"m_notifications\s*==\s*nullptr", settingdialog):
        problems.append("settingdialog.cpp: setUp() 缺少空指针 guard（release 防线）")

    return problems


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    mw_path = root / "src/app/shell/mainwindow.cpp"
    sd_path = root / "src/app/views/dialogs/settingdialog.cpp"
    problems: list[str] = []
    for path in (mw_path, sd_path):
        if not path.exists():
            problems.append(f"{path}: 文件不存在")
    if problems:
        print("FAIL: SettingDialog 接线门禁文件缺失")
        for p in problems:
            print("  " + p)
        return 1

    mw = strip_comments(mw_path.read_text(encoding="utf-8", errors="replace"))
    sd = strip_comments(sd_path.read_text(encoding="utf-8", errors="replace"))
    problems = check_text(mw, sd)
    if problems:
        print("FAIL: R2-H3 SettingDialog 接线契约被破坏")
        for p in problems:
            print("  " + p)
        return 1

    print("OK: NotificationService 先于 SettingDialog 构造，非空契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
