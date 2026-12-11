#!/usr/bin/env python3
"""Reject log statements that would dump request/response payloads.

12306 payloads carry passenger_id_no (证件号), session tokens and SMTP AUTH
credentials.  Historical leaks: `qDebug() << param.get()`, `qDebug() << content`
on JSON parse failure, and the whole SMTP session (`qDebug() << data`) which
contains the base64 AUTH PLAIN exchange.

The review of the redaction gate found it only matched three exact
`qDebug() <<` shapes, only scanned `.cpp`, only looked at one line at a time and
ignored `qInfo/qWarning/qCritical`, `.noquote()`, `.toUtf8()` and `std::cerr`.
A second review found two more holes, both closed here:

* the gate never looked at `include/` — an inline `qWarning` in a header was
  invisible;
* the gate did not know about the project's own log bus.  "日志只有一个出口"
  (ARCHITECTURE.md) makes `LogBus::post` *the* sink, and a line like
  `logBus->post(content)` used to pass the gate with a green light.

This version:

* scans `.cpp` and `.h` under `src/`, `lib/` **and** `include/`;
* covers qDebug/qInfo/qWarning/qCritical/qFatal, std::cerr and std::cout;
* covers `LogBus::post(...)` — the one log exit the project promises;
* joins statements so multi-line stream expressions are checked as one unit;
* sees through `.noquote()`, `.toUtf8()`, `.toStdString()`, `QString::fromUtf8(...)`;
* flags a value expression that is a known payload carrier.

Escape hatch: end the statement with `// redaction-gate: allow - <reason>` when
the logged value is provably not sensitive (for example a byte count that
happens to be stored in a variable called `data`).
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIP_DIRS = {"build", ".git", "tests", "fixtures"}
# CPL-1：cdnproxy 是独立的 C++ 可执行文件，同样处理登录/下单载荷，原先不在
# 扫描范围内，往它的 printf/qDebug 里灌 Cookie 也全绿。纳入统一扫描。
SCAN_DIRS = ("src", "lib", "include", "cdnproxy")
SUFFIXES = {".cpp", ".h"}

# Statements that write to a log sink.
# CPL-1：补上 printf 家族（printf/fprintf/sprintf/snprintf/puts/fputs 及
# std:: 限定形式）——它们是 cdnproxy 等 C 风格模块最常见的野生出口。
SINKS = re.compile(
    r"\b(?:qDebug|qInfo|qWarning|qCritical|qFatal)\s*\(|"
    r"\bstd::(?:cerr|cout|clog)\b|\bQTextStream\s*\(\s*stderr\s*\)|"
    r"(?:\bstd::)?\b(?:printf|fprintf|sprintf|snprintf|puts|fputs)\s*\("
)

# 日志总线也是 sink。
#
# 项目的不变量是"日志只有一个出口"（ARCHITECTURE.md）：出口是 LogBus::post。
# 门禁却只盯着 qDebug/qWarning 这些"野生"出口，于是往唯一出口里灌载荷
# 反而能全绿通过——这正是审查实测出来的漏洞。
LOG_POST = re.compile(
    r"\b\w*(?:log|Log)\w*\s*->\s*post\s*\(|"
    r"\b(?:core::)?LogBus\s*::\s*post\s*\("
)

# Value expressions that are (or carry) whole payloads.  Matched after the
# stream extraction operator, so `param.keys()` / `param.size()` stay allowed.
SENSITIVE = re.compile(
    r"(?:\bparam(?:s)?\b|\bvarMap\b|\bcontent\b|\bbody\b|\brequestBody\b|"
    r"\bresponseBody\b|\bpayload\b|\brawData\b|\brawReply\b|\breadAll\s*\()"
)
# `<< data` is a payload in the SMTP session reader; `data.size()` is not.
BARE_DATA = re.compile(r"(?:^|<<)\s*data\s*(?=(?:<<|;|$|\)))")

ALLOW_MARKER = "redaction-gate: allow"


def strip_comments(text: str) -> str:
    """Remove // and /* */ comments, keeping string literals intact."""
    out = []
    i, size = 0, len(text)
    while i < size:
        ch = text[i]
        if ch in "\"'":
            quote = ch
            out.append(ch)
            i += 1
            while i < size:
                out.append(text[i])
                if text[i] == "\\":
                    if i + 1 < size:
                        out.append(text[i + 1])
                        i += 2
                        continue
                elif text[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if text.startswith("//", i):
            end = text.find("\n", i)
            i = size if end < 0 else end
            continue
        if text.startswith("/*", i):
            end = text.find("*/", i + 2)
            i = size if end < 0 else end + 2
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def statements(code: str):
    """Split on top-level semicolons so multi-line streams become one unit."""
    # Only paren/bracket nesting matters: a function body's braces must not stop
    # the split, otherwise every statement inside a function is skipped.
    depth = 0
    start = 0
    for index, ch in enumerate(code):
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth = max(0, depth - 1)
        elif ch == ";" and depth == 0:
            yield start, code[start:index]
            start = index + 1


def line_of(code: str, offset: int) -> int:
    return code.count("\n", 0, offset) + 1


SAFE_ACCESSOR = re.compile(
    r"^\s*[\w]+\.(?:size|length|count|keys|isEmpty)\s*\(\s*\)\s*$"
)


def is_sensitive(expr: str) -> bool:
    # String literals are labels, not payloads: `"empty body"` must stay allowed.
    without_strings = re.sub(r'"(?:[^"\\]|\\.)*"', '""', expr)
    # Drop decorations that do not change what is printed.
    normalized = re.sub(r"\.(?:noquote|toUtf8|toStdString|toLatin1|trimmed|simplified)\s*\(\s*\)",
                        "", without_strings)
    normalized = re.sub(r"QString::from(?:Utf8|Local8Bit|Latin1)\s*\(", "(", normalized)
    # `param.keys()` / `content.size()` / `.arg(content.size())` print names and
    # counts, never the payload: erase those accessors before looking for carriers.
    if SAFE_ACCESSOR.match(normalized):
        return False
    # `QString(...).arg(content.size())` still only prints a number, so drop it
    # before the generic accessor removal below eats the inner `.size()`.
    normalized = re.sub(r"\.arg\(\s*[^()]*\.(?:size|length|count)\s*\(\s*\)\s*\)", "", normalized)
    normalized = re.sub(r"\.(?:size|length|count|keys|isEmpty)\s*\(\s*\)", "", normalized)
    if SENSITIVE.search(normalized):
        return True
    return bool(BARE_DATA.search(normalized))


def split_arguments(text: str):
    """Split a call's argument list on top-level commas."""
    parts = []
    depth = 0
    start = 0
    for index, ch in enumerate(text):
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth = max(0, depth - 1)
        elif ch == "," and depth == 0:
            parts.append(text[start:index])
            start = index + 1
    parts.append(text[start:])
    return parts


def call_arguments(statement: str, pattern) -> list[str]:
    """实参提取：对给定调用正则的每个匹配，取出其括号内的顶层实参。"""
    args = []
    for match in pattern.finditer(statement):
        index = match.end()  # just after the opening parenthesis
        depth = 1
        while index < len(statement) and depth > 0:
            ch = statement[index]
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
                if depth == 0:
                    break
            index += 1
        args.extend(split_arguments(statement[match.end():index]))
    return args


# CPL-1：printf/fprintf/sprintf/snprintf/puts/fputs 家族。它们是函数实参而非
# 流表达式，必须和 post() 一样单独提取实参做敏感判定，否则只扩展 SINKS 正则
# 会"匹配到语句却判不出敏感值"，泄漏照样全绿。
PRINTF_CALL = re.compile(
    r"(?:\bstd::)?\b(?:printf|fprintf|sprintf|snprintf|puts|fputs)\s*\("
)


def post_arguments(statement: str):
    """Arguments passed to LogBus::post(...) — the one log exit we promise."""
    return call_arguments(statement, LOG_POST)


def scan(path: Path):
    raw = path.read_text(encoding="utf-8", errors="replace")
    code = strip_comments(raw)
    hits = []
    for offset, statement in statements(code):
        if not SINKS.search(statement) and not LOG_POST.search(statement):
            continue
        if ALLOW_MARKER in raw:
            marker_line = line_of(code, offset)
            # Only honour the marker when it sits on this statement's own text.
            tail = raw.splitlines()[marker_line - 1: marker_line + statement.count("\n")]
            if any(ALLOW_MARKER in line for line in tail):
                continue
        sensitive = False
        for match in re.finditer(r"<<", statement):
            rest = statement[match.end():]
            expr = rest.split("<<", 1)[0]
            if is_sensitive(expr):
                sensitive = True
                break
        if not sensitive:
            # 日志总线 / printf 家族的实参不是流表达式，要单独看。
            for expr in post_arguments(statement) + call_arguments(statement, PRINTF_CALL):
                if is_sensitive(expr):
                    sensitive = True
                    break
        if sensitive:
            hits.append((line_of(code, offset), " ".join(statement.split())[:200]))
    return hits


def main(argv):
    # 兼容两种用法：
    #   check_redaction.py <file>...        （selftest 显式传目标文件）
    #   check_redaction.py [--root DIR]     （run_gates.py 转发 root）
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument("--root", default=None)
    known, _ = ap.parse_known_args(argv[1:])
    root = Path(known.root).resolve() if known.root else ROOT

    explicit = [arg for arg in argv[1:] if not arg.startswith("--root")
                and not (known.root and arg == known.root)]
    targets = [Path(arg) for arg in explicit]
    if not targets:
        targets = [p for base in SCAN_DIRS
                   for p in (root / base).rglob("*")
                   if p.suffix in SUFFIXES and not (set(p.parts) & SKIP_DIRS)]
    # 扫描 0 文件视为失败（TC-5 统一约定）。
    if not targets:
        print(f"FAIL: 扫描范围为空（{root} 下无 {'/'.join(SCAN_DIRS)} 源文件）")
        return 1
    violations = []
    for path in sorted(targets):
        for number, text in scan(path):
            violations.append(f"{path}:{number}: {text}")
    if violations:
        print("Sensitive request/response data would be written to a log sink:")
        for line in violations:
            print("  " + line)
        print("\nLog param names, a byte count or a redacted field list instead;")
        print("or justify with `// redaction-gate: allow - <reason>`.")
        return 1
    print(f"OK: no request/response payloads go through log sinks ({len(targets)} files)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
