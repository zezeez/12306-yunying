#!/usr/bin/env python3
"""固定 bool 配置值的字符串解析契约。

QSettings 在 ini/注册表里把 bool 写成 "true"/"false"，读回来是 QString。
Qt 的 QVariant("false").toBool() 却是 true，所以 bool 分支必须显式解析字符串，
不能靠 canConvert<bool>() + toBool() 兜底。这里把这条约束变成机器可检的门禁：

  * Bool 分支必须显式处理 QMetaType::QString，并只认 true/false/1/0；
  * QString 分支内不得出现 toBool()（那正是语义反转的来源）；
  * 提取出的 coerceConfigValue() 必须声明在 config_store.h 中，便于单测。

用法：
    python scripts/check_config_coercion.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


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
        out.append(c)
        i += 1
    return "".join(out)


def braced_body(text: str, start: int) -> str:
    """取 start 之后第一个 { 到配对 } 之间的内容。"""
    open_at = text.find("{", start)
    if open_at < 0:
        return ""
    depth = 0
    for i in range(open_at, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[open_at + 1:i]
    return ""


def main() -> int:
    parser = argparse.ArgumentParser(description="检查 bool 配置字符串解析契约")
    parser.add_argument("--root", default=str(ROOT), help="仓库根目录")
    args = parser.parse_args()
    root = Path(args.root).resolve()

    problems: list[str] = []
    store_path = root / "src/core/config/config_store.cpp"
    header_path = root / "include/core/config/config_store.h"
    test_path = root / "tests/core/config/tst_config.cpp"

    if not store_path.exists():
        print("FAIL: config_store.cpp 不存在")
        return 1

    text = store_path.read_text(encoding="utf-8", errors="replace")

    if "coerceToFieldType" in text:
        problems.append("config_store.cpp: 仍存在旧的 coerceToFieldType")

    bool_match = re.search(
        r"case\s+ConfigValueType::Bool:(.*?)case\s+ConfigValueType::Int:",
        text,
        re.S,
    )
    if not bool_match:
        problems.append("config_store.cpp: 找不到 Bool 转换分支")
    else:
        block = bool_match.group(1)
        required = [
            (r"QMetaType::QString", "QString 分支"),
            (r'QStringLiteral\("true"\)', "true 字面量"),
            (r'QStringLiteral\("false"\)', "false 字面量"),
            (r"Qt::CaseInsensitive", "大小写不敏感比较"),
            (r"return\s+QVariant\(\)", "非法串拒绝"),
        ]
        for pattern, label in required:
            if not re.search(pattern, block):
                problems.append(f"config_store.cpp: Bool 分支缺少{label}")

        qstring_match = re.search(
            r"if\s*\(value\.typeId\(\)\s*==\s*QMetaType::QString\)",
            block,
        )
        if not qstring_match:
            problems.append("config_store.cpp: Bool 分支没有独立的 QString 处理块")
        else:
            qstring_body = strip_comments(braced_body(block, qstring_match.start()))
            if "toBool()" in qstring_body:
                problems.append("config_store.cpp: QString 分支不得使用 toBool()（\"false\" 会被读成 true）")

    if not header_path.exists():
        problems.append("config_store.h 不存在")
    elif not re.search(r"coerceConfigValue\s*\(", header_path.read_text(encoding="utf-8", errors="replace")):
        problems.append("config_store.h: 缺少可单测的 coerceConfigValue 声明")

    if test_path.exists():
        test_text = test_path.read_text(encoding="utf-8", errors="replace")
        for slot in ("storedBoolStringKeepsMeaning", "nonBooleanStringIsRejected"):
            if slot not in test_text:
                problems.append(f"tst_config.cpp: 缺少 {slot} 用例")

    if problems:
        print("FAIL: bool 配置字符串解析契约被破坏")
        for item in problems:
            print("  " + item)
        return 1

    print("OK: bool 配置显式解析 true/false，非法串被拒绝")
    return 0


if __name__ == "__main__":
    sys.exit(main())
