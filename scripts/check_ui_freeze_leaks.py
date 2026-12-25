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


def function_body(text: str, signature: str) -> str:
    m = re.search(re.escape(signature) + r"\s*\([^)]*\)\s*(?:const\s*)?\{", text)
    if m is None:
        return ""
    start = m.end()
    depth = 1
    i = start
    while i < len(text) and depth > 0:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    return text[start:i - 1]


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    # N63：所有改条目/顺序的入口必须 isEdit 守卫。
    dl = strip_comments((root / "src/app/views/widgets/doublelistwidget.cpp").read_text(encoding="utf-8"))
    mutators = [
        "void DoubleListWidget::addLeftItem",
        "void DoubleListWidget::delLeftItem",
        "void DoubleListWidget::addRightItem",
        "void DoubleListWidget::delRightItem",
        "bool DoubleListWidget::moveLeftItemToRight",
        "bool DoubleListWidget::moveRightItemToLeft",
        "bool DoubleListWidget::moveLeftItemToRightByKey",
        "bool DoubleListWidget::moveRightItemToLeftByKey",
        "void DoubleListWidget::moveCurrentLeftItemToRight",
        "void DoubleListWidget::moveCurrentLeftItemToRightAll",
        "void DoubleListWidget::moveCurrentRightItemToLeft",
        "void DoubleListWidget::moveCurrentRightItemToLeftAll",
        "void DoubleListWidget::moveRightItemUp",
        "void DoubleListWidget::moveRightItemDown",
        "void DoubleListWidget::clearLeftList",
        "void DoubleListWidget::clearRightList",
        "void DoubleListWidget::clearList",
    ]
    for sig in mutators:
        body = function_body(dl, sig)
        if not body:
            problems.append(f"doublelistwidget.cpp: 找不到 {sig}（N63）")
        elif "if (!isEdit)" not in body.split("\n", 2)[0] + body[:80]:
            # 守卫必须在函数体开头附近
            head = body[:80]
            if "if (!isEdit)" not in head:
                problems.append(f"doublelistwidget.cpp {sig}: 入口未做 isEdit 冻结守卫（N63）")
    # setContent 不得被 isEdit 误伤（纯渲染）。
    sc = function_body(dl, "void DoubleListWidget::setContent")
    if "if (!isEdit)" in sc:
        problems.append("doublelistwidget.cpp setContent: 纯渲染被冻结守卫误伤（N63）")

    # N66：present 的 SelectionModel 更新受 !grabbing && !m_flowActive 守卫。
    # P1-32 起 present() 改为返回 TrainTablePresentInfo，按函数名匹配避免返回类型变化误报。
    tt = strip_comments((root / "src/app/presentation/traintablecontroller.cpp").read_text(encoding="utf-8"))
    present = function_body(tt, "TrainTableController::present")
    m = re.search(r"if \(m_selection != nullptr && !grabbing && !m_flowActive\)\s*\{[\s\S]*?addTrains", present)
    if m is None:
        problems.append("traintablecontroller.cpp present: SelectionModel 更新未受 grabbing/flow 守卫（N66）")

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
