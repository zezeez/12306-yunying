#!/usr/bin/env python3
"""Reject qDebug() statements that would dump request bodies or raw responses.

12306 payloads carry passenger_id_no (证件号) and session tokens.  Two leaks were
already found in review: `qDebug() << param.get()` in the candidate/submit flow and
`qDebug() << content` when a JSON response fails to parse.  Both printed to stderr,
which release builds keep.  This gate fails the build if such a statement comes back.

Allowed instead: log the param names (`param.keys()`) or the byte count.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIP_DIRS = {"build", ".git", "tests", "fixtures"}

# Anything after `<<` that is the whole request/response text.
SINKS = re.compile(r"qDebug\(\)\s*<<\s*(?:param\.get\(\)|content\s*;|varMap\s*;)")
SCAN_DIRS = ("src", "lib")


def strip_comment(line: str) -> str:
    # Good enough: a sink never sits inside a string literal, so trimming at the
    # first `//` cannot hide a violation.
    return line.split("//", 1)[0]


def scan(path: Path):
    hits = []
    for number, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
        code = strip_comment(line)
        if "qDebug()" in code and SINKS.search(code):
            hits.append((number, line.strip()))
    return hits


def main(argv):
    targets = [Path(arg) for arg in argv[1:]]
    if not targets:
        targets = [p for base in SCAN_DIRS
                   for p in (ROOT / base).rglob("*.cpp")
                   if not (set(p.parts) & SKIP_DIRS)]
    violations = []
    for path in sorted(targets):
        for number, text in scan(path):
            violations.append(f"{path}:{number}: {text}")
    if violations:
        print("Sensitive request/response data would be written to stderr:")
        for line in violations:
            print("  " + line)
        print("\nLog param names or byte counts instead; see ARCHITECTURE.md.")
        return 1
    print("OK: no request/response bodies go through qDebug()")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
