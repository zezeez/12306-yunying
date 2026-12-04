#!/usr/bin/env python3
"""把「已选车次 = core::trainLabel 生成的键」这条约定固定下来。

评审结论（High）：界面把车次列表的展示文本按空格切开再拼键，右括号被吃掉，
拼出来的 "G1 (北京南 上海虹桥" 与算法用的 "G1 (北京南 上海虹桥)" 永远不相等，
用户勾选的车次对选车算法完全不可见；界面同时还并行维护了两份影子 QStringList，
文本型移动会在源侧留下陈旧项。

修复后：

  * 选择键由 core::trainLabel 从结构化字段生成（core::TrainChoice），
    展示文本只是给人看的；
  * 列表项用 Qt::UserRole 携带键，移动与读取都按键走；
  * DoubleListWidget 只有控件里的一份状态，没有影子表。

本门禁扫描 src/include，禁止这些旧形态回潮；注释与字符串字面量先剥掉，
避免说明文字触发误报。

Run:  python scripts/check_selection_key.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# 已经退役的名字：一旦复活就说明有人又在手工拼车次串。
RETIRED = (
    "trainLabelMatchPrefix",  # 反解析展示文本用的补丁函数
    "leftListString",         # 影子表
    "rightListString",        # 影子表
)

# 对话框里不许出现的写法：拼串、切文本、反解析。
TRAINNO_DIALOG_FORBIDDEN = (
    (re.compile(r"\btrainLabel\s*\("), "must not build the selection key itself; "
                                          "use core::TrainChoice / core::trainLabel"),
    (re.compile(r"\btrainLabelWithTime\s*\("), "must not build the display text itself; "
                                                 "use core::TrainChoice::displayLabel()"),
    (re.compile(r"\.split\s*\("), "must not reverse-parse the display text"),
    (re.compile(r"\brightListContent\s*\("), "must read the selection by key "
                                               "(rightListKeys()), not by display text"),
)


def strip_code(text: str) -> str:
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
                out.append(nxt)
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


def check_retired(text: str) -> list[tuple[int, str]]:
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for name in RETIRED:
        for match in re.finditer(r"\b" + re.escape(name) + r"\b", code):
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, f"'{name}' is retired; the selection key is a core::trainLabel"))
    return findings


def check_trainno_dialog(text: str) -> list[tuple[int, str]]:
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for pattern, reason in TRAINNO_DIALOG_FORBIDDEN:
        for match in pattern.finditer(code):
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, f"train selection dialog {reason}"))
    return findings


def check_dialog_reads_keys(text: str) -> list[str]:
    """正向检查：写回选择模型时必须按键读列表。"""
    code = strip_code(text)
    if "rightListKeys()" not in code:
        return ["train selection dialog must read the selected trains by key "
                "(rightListKeys())"]
    return []


def selftest() -> bool:
    bad_dialog = [
        'const QStringList part = item.split(" ");',
        'const QString label = core::trainLabel(item->text(), item1->text(), item2->text());',
        'const QString text = core::trainLabelWithTime(a, b, c, d, e, f);',
        'for (const QString &item : dListWidget->rightListContent()) {',
    ]
    good_dialog = [
        'const QStringList keys = dListWidget->rightListKeys();',
        'dListWidget->moveLeftItemToRightByKey(trainLabel);',
        'const QString label = choice.label();',
        'const QString display = choice.displayLabel();',
    ]
    ok = True
    for snippet in bad_dialog:
        if not check_trainno_dialog(snippet):
            print(f"SELFTEST: missed reverse-parse pattern: {snippet}")
            ok = False
    for snippet in good_dialog:
        found = check_trainno_dialog(snippet)
        if found:
            print(f"SELFTEST: false positive: {snippet} -> {found}")
            ok = False
    if not check_retired("QStringList rightListString;"):
        print("SELFTEST: missed retired shadow list")
        ok = False
    if not check_retired("core::trainLabelMatchPrefix(trainInfo);"):
        print("SELFTEST: missed retired prefix helper")
        ok = False
    if check_retired("const QString key = choice.label();"):
        print("SELFTEST: false positive on retired symbol")
        ok = False
    if not check_dialog_reads_keys("void syncSelection() { m_selection->setTrains(list, set); }"):
        print("SELFTEST: missed missing rightListKeys()")
        ok = False
    if check_dialog_reads_keys("const QStringList keys = dListWidget->rightListKeys();"):
        print("SELFTEST: false positive on rightListKeys()")
        ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[tuple[str, int, str]] = []
    for base in ("src", "include"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            rel = path.relative_to(root).as_posix()
            text = path.read_text(encoding="utf-8", errors="replace")
            for lineno, reason in check_retired(text):
                violations.append((rel, lineno, reason))
            if path.name == "trainnodialog.cpp":
                for lineno, reason in check_trainno_dialog(text):
                    violations.append((rel, lineno, reason))
                for reason in check_dialog_reads_keys(text):
                    violations.append((rel, 1, reason))

    if violations:
        print(f"SELECTION KEY VIOLATIONS ({len(violations)})\n")
        for rel, lineno, reason in violations:
            print(f"  {rel}:{lineno} {reason}")
        return 1

    print("OK: the selected-train key stays a core::trainLabel and lists keep one source of truth")
    return 0


if __name__ == "__main__":
    sys.exit(main())
