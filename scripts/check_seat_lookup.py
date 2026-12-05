#!/usr/bin/env python3
"""固定 SeatTypeCatalog 五个查询为 O(1) 索引查找。

席别表原本只有 14 行，表面上"扫一遍很快"，但查询是选票热路径：
byField/byName/bySubmitCode/byPriceCode/byTicketIndex 每被调用一次就遍历
一次事实表，行数增长或调用密度上升都会线性放大。现在事实表只在构建索引时
遍历一次，五个函数只做定长数组下标访问或 QHash 查找。

本门禁只做一件事：这五个函数体里不许再出现循环、对 table()/all() 的调用，
并且必须命中预建索引（lookup() + 对应索引名）。这样"改成线性扫描"会当场
失败，而不需要靠人记住复杂度约定。

Run:  python scripts/check_seat_lookup.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

TARGET = "src/core/domain/seat_type_catalog.cpp"

# 函数名 -> 必须命中的预建索引成员
INDEXES = {
    "byField": "byFieldIndex",
    "byName": "byNameIndex",
    "bySubmitCode": "bySubmitCodeIndex",
    "byPriceCode": "byPriceCodeIndex",
    "byTicketIndex": "byFieldIndex",
}

FUNC_RE = re.compile(
    r"\bconst\s+SeatTypeInfo\s*\*\s*SeatTypeCatalog::"
    r"(byField|byName|bySubmitCode|byPriceCode|byTicketIndex)\s*\([^{;]*\)\s*\{"
)
LOOP_RE = re.compile(r"\b(?:for|while|do)\b")
SCAN_RE = re.compile(r"\b(?:table|all)\s*\(")
FIND_RE = re.compile(r"\bstd::find(?:_if)?\s*\(")


def strip_code(text: str) -> str:
    """把注释和字符串字面量刷成空格，保留换行与字符位置（行号仍准确）。"""
    out = list(text)
    i, n = 0, len(text)
    in_line = in_block = False
    quote = ""
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_line:
            if c == "\n":
                in_line = False
            else:
                out[i] = " "
            i += 1
            continue
        if in_block:
            if c == "*" and nxt == "/":
                out[i] = out[i + 1] = " "
                in_block = False
                i += 2
                continue
            if c != "\n":
                out[i] = " "
            i += 1
            continue
        if quote:
            if c == "\\":
                out[i] = " "
                if i + 1 < n and text[i + 1] != "\n":
                    out[i + 1] = " "
                i += 2
                continue
            if c == quote:
                out[i] = " "
                quote = ""
            elif c != "\n":
                out[i] = " "
            i += 1
            continue
        if c == "/" and nxt == "/":
            out[i] = out[i + 1] = " "
            in_line = True
            i += 2
            continue
        if c == "/" and nxt == "*":
            out[i] = out[i + 1] = " "
            in_block = True
            i += 2
            continue
        if c in ('"', "'"):
            out[i] = " "
            quote = c
        i += 1
    return "".join(out)


def body_at(code: str, brace: int) -> str:
    """从 '{' 的下标开始做括号配对，连同大括号一起返回函数体。"""
    depth = 0
    for i in range(brace, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return code[brace : i + 1]
    return code[brace:]


def check_body(name: str, body: str) -> list[str]:
    findings: list[str] = []
    if LOOP_RE.search(body):
        findings.append(f"{name} must not loop over the seat table; read the prebuilt index")
    if SCAN_RE.search(body):
        findings.append(f"{name} must not call table()/all(); those walk the whole table")
    if FIND_RE.search(body):
        findings.append(f"{name} must not use std::find; that is a linear scan")
    if "lookup()" not in body:
        findings.append(f"{name} must read the prebuilt index via lookup()")
    index = INDEXES[name]
    if index not in body:
        findings.append(f"{name} must read lookup().{index}")
    return findings


def check_source(text: str) -> list[tuple[int, str]]:
    code = strip_code(text)
    findings: list[tuple[int, str]] = []
    seen: set[str] = set()
    for match in FUNC_RE.finditer(code):
        name = match.group(1)
        seen.add(name)
        lineno = code[: match.start()].count("\n") + 1
        body = body_at(code, match.end() - 1)
        for reason in check_body(name, body):
            findings.append((lineno, reason))
    for name in sorted(set(INDEXES) - seen):
        findings.append((1, f"SeatTypeCatalog::{name} is missing or has an unexpected signature"))
    if not re.search(r"\bstatic\s+const\s+SeatLookup\b", code):
        findings.append((1, "the seat indexes must be built once in a static const SeatLookup"))
    for index in sorted(set(INDEXES.values())):
        if re.search(r"\b" + index + r"\s*;", code) is None:
            findings.append((1, f"lookup() is missing the prebuilt member {index}"))
    return findings


def selftest() -> bool:
    good = {
        "byField": """
const SeatTypeInfo *SeatTypeCatalog::byField(int fieldIndex)
{
    const int index = ticketIndex(fieldIndex);
    if (index < 0) {
        return nullptr;
    }
    return lookup().byFieldIndex[index];
}
""",
        "byName": """
const SeatTypeInfo *SeatTypeCatalog::byName(const QString &name)
{
    if (name.isEmpty()) {
        return nullptr;
    }
    return lookup().byNameIndex.value(name, nullptr);
}
""",
    }
    bad = {
        "byField": """
const SeatTypeInfo *SeatTypeCatalog::byField(int fieldIndex)
{
    for (const SeatTypeInfo &row : table()) {
        if (int(row.field) == fieldIndex) {
            return &row;
        }
    }
    return nullptr;
}
""",
        "bySubmitCode": """
const SeatTypeInfo *SeatTypeCatalog::bySubmitCode(QChar code)
{
    return lookup().byFieldIndex.value(code.unicode(), nullptr);
}
""",
        "byPriceCode": """
const SeatTypeInfo *SeatTypeCatalog::byPriceCode(QChar code)
{
    const auto it = std::find_if(all().cbegin(), all().cend(), match);
    return it == all().cend() ? nullptr : &*it;
}
""",
    }
    ok = True
    for name, body in good.items():
        if check_body(name, body):
            print(f"SELFTEST: false positive on O(1) {name}: {check_body(name, body)}")
            ok = False
    for name, body in bad.items():
        if not check_body(name, body):
            print(f"SELFTEST: missed linear/wrong-index {name}")
            ok = False
    tricky = '// for (...) table()\n// const char *text = "while (all())";\n'
    stripped = strip_code(tricky)
    if LOOP_RE.search(stripped) or SCAN_RE.search(stripped):
        print("SELFTEST: comment or string triggered a false positive")
        ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    path = root / TARGET
    if not path.is_file():
        print(f"MISSING: {TARGET}")
        return 1
    violations = check_source(path.read_text(encoding="utf-8", errors="replace"))
    if violations:
        print(f"SEAT LOOKUP VIOLATIONS ({len(violations)})\n")
        for lineno, reason in violations:
            print(f"  {TARGET}:{lineno} {reason}")
        return 1
    print("OK: SeatTypeCatalog lookups are prebuilt O(1) indexes, not table scans")
    return 0


if __name__ == "__main__":
    sys.exit(main())
