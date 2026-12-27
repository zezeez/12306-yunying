#!/usr/bin/env python3
"""守住 R2-H3：SettingDialog 拿到的 NotificationService 必须非空。

2026-12-14 第二轮评审 H3 的根因：MainWindow 构造函数里 createDockWidget()
（其中 new SettingDialog(m_notifications, ...) 并把指针转给 7 个设置页）
在 m_notifications = new NotificationService(...) 之前执行，导致 7 个页面
永久持有 nullptr。微信"测试"按钮直接 m_notifications->sendWxNotify() 崩溃，
邮件测试与 wireServiceEvents() 静默失效。这类顺序错误编译器与运行期测试
都无感知，故用静态门禁把构造顺序与非空契约变成可检事实。

F41：检查改为按函数体/构造 initializer 解析，不再拿全文件子串硬判顺序，
也不再只认 Q_ASSERT 一种写法。现在校验三件事：
  1. MainWindow 构造函数体内 m_notifications 的初始化（成员 initializer 或
     `= new` 赋值）早于 createDockWidget() 调用；
  2. createDockWidget() 函数体内 SettingDialog 用 m_notifications 构造；
  3. SettingDialog 构造函数有某种 fail-fast（Q_ASSERT/Q_CHECK_PTR/qFatal/throw/
     早退 guard），setUp() 另有 release 下仍生效的空指针 guard，且 7 个设置页
     都拿到同一个 m_notifications。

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


def function_region(text: str, header_re: str) -> tuple[int, int, int] | None:
    """返回 (声明起点, 左花括号, 右花括号)。用括号配对定位，不受注释/缩进影响。"""
    m = re.search(header_re, text)
    if m is None:
        return None
    brace = text.find("{", m.end())
    if brace < 0:
        return None
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return m.start(), brace, i
    return None


def check_text(mainwindow: str, settingdialog: str) -> list[str]:
    """输入为已去注释的源码，返回违规说明列表。"""
    problems: list[str] = []

    mw_ctor = function_region(mainwindow, r"MainWindow::MainWindow\s*\(")
    mw_create = function_region(mainwindow, r"void\s+MainWindow::createDockWidget\s*\(")
    if mw_ctor is None:
        problems.append("mainwindow.cpp: 找不到 MainWindow 构造函数")
    if mw_create is None:
        problems.append("mainwindow.cpp: 找不到 MainWindow::createDockWidget() 定义")

    if mw_ctor is not None:
        decl_start, brace, end = mw_ctor
        header = mainwindow[decl_start:brace]
        body = mainwindow[brace:end]
        # 构造 initializer 与函数体赋值都算初始化；不再假设一定是 `= new` 写法。
        creates = [m.start() for m in re.finditer(
            r"m_notifications\s*(?:\(|=\s*new\b)", header)]
        creates.extend(brace + m.start() for m in re.finditer(
            r"m_notifications\s*=\s*new\b", body))
        calls = [brace + m.start() for m in re.finditer(
            r"\bcreateDockWidget\s*\(\s*\)\s*;", body)]
        if not creates:
            problems.append("mainwindow.cpp: MainWindow 构造函数没有初始化 m_notifications")
        if not calls:
            problems.append("mainwindow.cpp: MainWindow 构造函数没有调用 createDockWidget()")
        if creates and calls and min(creates) > min(calls):
            problems.append(
                "mainwindow.cpp: m_notifications 的初始化晚于 createDockWidget() 调用，"
                "SettingDialog 会拿到 nullptr（R2-H3 根因）")

    if mw_create is not None:
        _, brace, end = mw_create
        create_body = mainwindow[brace:end]
        if not re.search(
            r"new\s+SettingDialog\s*\(\s*m_notifications\b", create_body):
            problems.append(
                "mainwindow.cpp: createDockWidget() 中 SettingDialog 必须用 m_notifications 构造")

    sd_ctor = function_region(settingdialog, r"SettingDialog::SettingDialog\s*\(")
    sd_setup = function_region(settingdialog, r"void\s+SettingDialog::setUp\s*\(")
    if sd_ctor is None:
        problems.append("settingdialog.cpp: 找不到 SettingDialog 构造函数")
    else:
        _, brace, end = sd_ctor
        ctor_body = settingdialog[brace:end]
        # F41：fail-fast 允许任何真正在构造期拒绝空指针的写法，不再死盯
        # Q_ASSERT(m_notifications != nullptr) 这一个子串。
        fail_fast = (
            re.search(
                r"\b(?:Q_ASSERT|Q_CHECK_PTR|Q_ASSERT_X|qFatal)\s*\([^)]*m_notifications\b",
                ctor_body)
            or re.search(r"\bthrow\b[^;]*m_notifications\b", ctor_body)
            or re.search(
                r"if\s*\(\s*!?\s*m_notifications\s*(?:==|!=)\s*nullptr\s*\)"
                r"[\s\S]{0,240}?\b(?:return|qFatal|throw)\b", ctor_body)
            or re.search(
                r"if\s*\(\s*!\s*m_notifications\s*\)"
                r"[\s\S]{0,240}?\b(?:return|qFatal|throw)\b", ctor_body)
        )
        if fail_fast is None:
            problems.append("settingdialog.cpp: 构造函数没有对 m_notifications 做 fail-fast")

    if sd_setup is None:
        problems.append("settingdialog.cpp: 找不到 SettingDialog::setUp() 定义")
    else:
        _, brace, end = sd_setup
        setup_body = settingdialog[brace:end]
        if not re.search(
            r"if\s*\(\s*m_notifications\s*==\s*nullptr\s*\)\s*\{"
            r"[\s\S]{0,240}?\breturn\b", setup_body):
            problems.append("settingdialog.cpp: setUp() 缺少 release 下仍生效的空指针 guard")
        pages = re.findall(r"new\s+app::\w*SettingsPage\s*\(([^;]*)\)", setup_body)
        if len(pages) < 7:
            problems.append(
                f"settingdialog.cpp: 只找到 {len(pages)} 个设置页（预期 7 个）")
        for args in pages:
            if "m_notifications" not in args:
                problems.append("settingdialog.cpp: 有设置页没有拿到 m_notifications")

    return problems


COVERAGE_FILES = {
    "applib_pro": "src/applib/applib.pro",
    "notify_pro": "tests/app/notify/notify.pro",
    "testcase_pri": "tests/testcase.pri",
    "notify_test": "tests/app/notify/tst_mailrequest.cpp",
    "tests_pro": "tests/tests.pro",
    "shell_test": "tests/app/shell/tst_mainwindow_shell.cpp",
}


def coverage_problems(texts: dict[str, str]) -> list[str]:
    """M35/M36：防“只留门禁不跑真实接线测试”的回潮（测试与目标接线必须存在）。"""
    problems: list[str] = []
    notify_pro = texts["notify_pro"]
    for token in ("NET_TESTS = 1", "SETTING_DIALOG_TESTS = 1"):
        if token not in notify_pro:
            problems.append(f"notify.pro: 缺少 {token}（M35/M36）")
    applib_pro = texts["applib_pro"]
    for token in ("notificationservice.cpp", "smtp.cpp", "settingdialog.cpp",
                  "generalsettingspage.cpp", "notifysettingspage.cpp",
                  "wxnotifysettingspage.cpp"):
        if token not in applib_pro:
            problems.append(f"applib.pro 缺少 {token}（M35/M36）")
    pri = texts["testcase_pri"]
    block_start = pri.find("contains(SETTING_DIALOG_TESTS, 1)")
    block = pri[block_start:block_start + 600] if block_start >= 0 else ""
    if "QT += widgets" not in block:
        problems.append("testcase.pri SETTING_DIALOG_TESTS 块缺少 QT += widgets（M35）")
    test_src = texts["notify_test"]
    for token in ("settingDialogWireServiceEventsDeliversServiceSignals",
                  "wireServiceEvents()", "NotificationService", "emit notifications.mailStatus"):
        if token not in test_src:
            problems.append(f"tst_mailrequest.cpp: 缺少真实接线测试要素 {token}（M36）")
    tests_pro = texts["tests_pro"]
    for token in ("app/notify", "app/shell"):
        if token not in tests_pro:
            problems.append(f"tests.pro SUBDIRS 缺少 {token}（M35）")
    shell_test = texts["shell_test"]
    for token in ("MainWindow window(", "clampToScreen()", "Qt::CTRL | Qt::Key_F", "logDock"):
        if token not in shell_test:
            problems.append(f"tst_mainwindow_shell.cpp: 缺少壳层 smoke 要素 {token}（M35）")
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
    cov_texts = {}
    for key, rel in COVERAGE_FILES.items():
        p = root / rel
        cov_texts[key] = p.read_text(encoding="utf-8", errors="replace") if p.exists() else ""
    problems.extend(coverage_problems(cov_texts))
    if problems:
        print("FAIL: R2-H3 SettingDialog 接线契约被破坏")
        for p in problems:
            print("  " + p)
        return 1

    print("OK: NotificationService 先于 SettingDialog 构造，非空契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
