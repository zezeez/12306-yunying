#!/usr/bin/env python3
"""守住新一轮评审 N63/N66/N12/N16 的 UI 冻结与泄漏契约。

N63：DoubleListWidget 所有会改条目/顺序的方法（含双击汇入的 moveCurrent、
     *All、排序、增删、clear）入口必须 `if (!isEdit)` 早退；setContent 是纯
     渲染，走 refreshList，不受冻结影响。
N66：TrainTableController::present 的 SelectionModel 更新必须在
     `!grabbing && !m_flowActive` 守卫内，避免冻结快照后被实时回包改写。
N12：NotifyManager 有析构统一清理置顶窗，showNext 无屏幕早退分支 delete。
N16：所有 `new QButtonGroup` 必须带父对象（this），不得进程级常驻泄漏。

用法：python scripts/check_ui_freeze_leaks.py [--root DIR]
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


def _brace_block(text: str, open_pos: int) -> str:
    """从 open_pos 的 '{' 提取到配对 '}' 的内部文本（不跨块）。"""
    if open_pos < 0 or open_pos >= len(text) or text[open_pos] != "{":
        return ""
    depth = 1
    i = open_pos + 1
    while i < len(text) and depth > 0:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    return text[open_pos + 1:i - 1] if depth == 0 else ""


def function_body(text: str, signature: str) -> str:
    m = re.search(re.escape(signature) + r"\s*\([^)]*\)\s*(?:const\s*)?\{", text)
    if m is None:
        return ""
    return _brace_block(text, m.end() - 1)


def function_bodies(text: str, qualified_name: str) -> list[str]:
    """按 Class::method 限定名提取全部重载的函数体（M38：不再只看第一个重载）。"""
    pat = re.compile(r"(?<![\w:])" + re.escape(qualified_name) + r"\s*\([^)]*\)\s*(?:const\s*)?\{")
    return [_brace_block(text, m.end() - 1) for m in pat.finditer(text)]


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    # N63：所有改条目/顺序的入口必须 isEdit 守卫。
    # M38：按 Class::method 遍历全部重载（最少重载数保底防漏检），守卫须位于
    # 函数体开头且块内确实 return（防空壳 if (!isEdit) {} 绕过）。
    dl = strip_comments((root / "src/app/views/widgets/doublelistwidget.cpp").read_text(encoding="utf-8"))
    mutators = {
        "addLeftItem": 3, "delLeftItem": 2, "addRightItem": 3, "delRightItem": 2,
        "moveLeftItemToRight": 1, "moveRightItemToLeft": 1,
        "moveLeftItemToRightByKey": 1, "moveRightItemToLeftByKey": 1,
        "moveCurrentLeftItemToRight": 1, "moveCurrentLeftItemToRightAll": 1,
        "moveCurrentRightItemToLeft": 1, "moveCurrentRightItemToLeftAll": 1,
        "moveRightItemUp": 1, "moveRightItemDown": 1,
        "clearLeftList": 1, "clearRightList": 1, "clearList": 1,
    }
    guard_re = re.compile(r"^\s*if\s*\(\s*!isEdit\s*\)\s*\{[^{}]*\breturn\b")
    for method, min_overloads in mutators.items():
        qual = f"DoubleListWidget::{method}"
        bodies = function_bodies(dl, qual)
        if len(bodies) < min_overloads:
            problems.append(
                f"doublelistwidget.cpp: {qual} 只找到 {len(bodies)} 个重载（预期至少 {min_overloads} 个，M38）")
        for index, body in enumerate(bodies):
            if not guard_re.match(body):
                problems.append(
                    f"doublelistwidget.cpp {qual} 重载#{index + 1}: 入口未做有效 isEdit 冻结守卫（N63/M38）")
    # setContent 不得被 isEdit 误伤（纯渲染）。
    sc = function_body(dl, "void DoubleListWidget::setContent")
    if "if (!isEdit)" in sc:
        problems.append("doublelistwidget.cpp setContent: 纯渲染被冻结守卫误伤（N63）")

    # M38：PassengerDialog 的变更入口也必须走受 isEdit 守卫的 DoubleListWidget，
    # 不得绕过 dListWidget 直接改内部 QListWidget，且抢票冻结入口必须同步冻结/解冻。
    pd_code = strip_comments((root / "src/app/views/dialogs/passengerdialog.cpp").read_text(encoding="utf-8"))
    for sig, token in (
        ("void PassengerDialog::addSelectedPassenger", "dListWidget"),
        ("void PassengerDialog::addUnSelectedPassenger", "dListWidget"),
        ("void PassengerDialog::clearPassenger", "dListWidget->clearList("),
    ):
        body = function_body(pd_code, sig)
        if not body or token not in body or "leftListWidget" in body or "rightListWidget" in body:
            problems.append(f"passengerdialog.cpp {sig}: 未委托受守卫的 dListWidget（N63/M38）")
    enter_body = function_body(pd_code, "void PassengerDialog::enterGrabTicketMode")
    exit_body = function_body(pd_code, "void PassengerDialog::exitGrabTicketMode")
    if "setDisableEdit()" not in enter_body or "setEnableEdit()" not in exit_body:
        problems.append("passengerdialog.cpp: enter/exitGrabTicketMode 未同步冻结/解冻 dListWidget（M38）")

    # N66：present 的 SelectionModel 更新受 !grabbing && !m_flowActive 守卫。
    # M38/L69：限定在该 if 块的作用域内部匹配，replaceKnownTrains 与 finishAddingTrains
    # 都必须在同一个守卫块内，禁止正则跨过闭合大括号匹配到块外代码。
    tt = strip_comments((root / "src/app/presentation/traintablecontroller.cpp").read_text(encoding="utf-8"))
    present = function_body(tt, "TrainTableController::present")
    guard_pat = re.compile(
        r"if\s*\(\s*m_selection\s*!=\s*nullptr\s*&&\s*!grabbing\s*&&\s*!m_flowActive\s*\)\s*\{")
    guarded_ok = False
    for gm in guard_pat.finditer(present):
        block = _brace_block(present, gm.end() - 1)
        if "replaceKnownTrains" in block and "finishAddingTrains" in block:
            guarded_ok = True
            break
    if not guarded_ok:
        problems.append(
            "traintablecontroller.cpp present: replaceKnownTrains/finishAddingTrains 须同在 grabbing/flow 守卫 if 块内（N66/M38/L69）")

    # N12：NotifyManager 析构 + 无屏幕早退 delete。
    nm = strip_comments((root / "lib/qt-notify/notifymanager.cpp").read_text(encoding="utf-8"))
    nm_h = (root / "lib/qt-notify/notifymanager.h").read_text(encoding="utf-8")
    if "~NotifyManager" not in nm_h:
        problems.append("notifymanager.h: 缺析构声明（N12）")
    dtor = function_body(nm, "NotifyManager::~NotifyManager")
    if "delete n" not in dtor and "delete notify" not in dtor:
        problems.append("notifymanager.cpp 析构: 未统一清理置顶窗（N12）")
    # showNext 里 screen.isEmpty 早退分支必须 delete notify。
    sn = function_body(nm, "void NotifyManager::showNext")
    em = re.search(r"if \(screen\.isEmpty\(\)\)\s*\{([\s\S]*?)\}", sn)
    if em is None or "delete notify" not in em.group(1):
        problems.append("notifymanager.cpp showNext: 无屏幕早退未 delete notify（N12）")

    # N16：所有 QButtonGroup 构造带父对象。
    for cpp in [
        "src/app/views/dialogs/passengerdialog.cpp",
        "src/app/views/dialogs/trainnodialog.cpp",
        "src/app/views/dialogs/seattypedialog.cpp",
        "src/app/views/dialogs/settings/grabsettingspage.cpp",
        "src/app/views/dialogs/settings/notifysettingspage.cpp",
        "src/app/views/widgets/querypanel.cpp",
    ]:
        text = strip_comments((root / cpp).read_text(encoding="utf-8"))
        for mm in re.finditer(r"new\s+QButtonGroup\s*(\([^;]*\))?", text):
            args = mm.group(1) or ""
            if "this" not in args:
                problems.append(f"{cpp}: new QButtonGroup 未带父对象（N16）")

    return problems


def selftest() -> bool:
    probe = "void f() { if (!isEdit) { return; } x(); }"
    return "if (!isEdit)" in function_body(probe, "void f")


def main() -> int:
    ap = argparse.ArgumentParser(description="校验 UI 冻结与泄漏契约")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = findings(root)
    if problems:
        print(f"UI FREEZE/LEAK VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 列表冻结/选模守卫/通知析构/QButtonGroup 所有权契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
