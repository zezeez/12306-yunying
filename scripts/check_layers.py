#!/usr/bin/env python3
"""Layering gate for the yunying tree.

Enforces the dependency direction the refactor is heading for:

    core  <-  app  <-  app/ui
      ^
     net (transport only)

Run:  python scripts/check_layers.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import PurePosixPath

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^">]+)[">]', re.MULTILINE)

QT_ALLOWED_IN_CORE = ("Q", "Qt")
STD_HEADERS = {
    "algorithm", "array", "atomic", "bitset", "cassert", "cctype", "cerrno",
    "chrono", "climits", "cmath", "cstddef", "cstdint", "cstdio", "cstdlib",
    "cstring", "ctime", "exception", "functional", "initializer_list",
    "iostream", "iterator", "limits", "list", "map", "memory", "mutex",
    "optional", "queue", "set", "sstream", "stack", "stdexcept", "string",
    "string_view", "tuple", "unordered_map", "unordered_set", "utility",
    "variant", "vector", "cstdarg", "cfloat", "clocale", "cwchar",
}

# Directories a layer must never reach into.
FORBIDDEN = {
    "core": ("app/", "nethelper.h", "mainwindow.h", "net/", "cookieapi.h"),
    "app": ("app/ui/", "mainwindow.h"),
    "net": ("app/", "mainwindow.h", "nethelper.h"),
}

# Identifiers that must not leak into the pure core.
CORE_FORBIDDEN_IDENTS = ("NetHelper", "MainWindow", "AppConfig", "QWidget",
                         "QMessageBox", "extern MainWindow")

# core/data is the shared data layer: it owns AppConfig/SessionData definitions,
# so the identifier scan is skipped there. Everything else in core must not
# touch those singletons.
DATA_LAYER = ("include/core/data/", "src/core/data/")

# Headers that are allowed although they live in another layer (shrink over time).
GRANDFATHERED = set()


def layer_of(path: str) -> str | None:
    p = path.replace("\\", "/")
    if p.startswith("src/core/") or p.startswith("include/core/"):
        return "core"
    if p.startswith("src/net/") or p.startswith("include/net/"):
        return "net"
    if p.startswith("src/app/ui/") or p.startswith("include/app/ui/"):
        return "ui"
    if p.startswith("src/app/") or p.startswith("include/app/"):
        return "app"
    return None


def is_qt(header: str) -> bool:
    head = header.split("/")[0]
    return head.startswith("Q") or header.startswith("Qt")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = os.path.abspath(args.root)

    violations: list[tuple[str, str]] = []
    scanned = 0

    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in (".git", "build", "node_modules")]
        for name in filenames:
            if not name.endswith((".cpp", ".h", ".hpp")):
                continue
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, root).replace("\\", "/")
            layer = layer_of(rel)
            if layer is None:
                continue
            scanned += 1
            try:
                text = open(full, encoding="utf-8", errors="replace").read()
            except OSError as exc:  # pragma: no cover
                violations.append((rel, f"unreadable: {exc}"))
                continue

            for header in INCLUDE_RE.findall(text):
                if header in GRANDFATHERED:
                    continue
                if header.startswith(FORBIDDEN.get(layer, ())):
                    violations.append((rel, f"include '{header}' crosses layer boundary"))
                    continue
                if layer == "core":
                    if is_qt(header) or header in STD_HEADERS:
                        continue
                    if header.startswith(("core/", "lib/")):
                        continue
                    if header.startswith(("app/", "net/", "12306.h")):
                        violations.append((rel, f"include '{header}' not available to core"))
                    continue

            if layer == "core" and not rel.startswith(("include/core/data/", "src/core/data/")):
                for ident in CORE_FORBIDDEN_IDENTS:
                    if re.search(r"\b" + re.escape(ident) + r"\b", text):
                        violations.append((rel, f"references '{ident}'"))

    if violations:
        print(f"LAYER VIOLATIONS ({len(violations)}) across {scanned} files\n")
        by_file: dict[str, list[str]] = {}
        for rel, msg in violations:
            by_file.setdefault(rel, []).append(msg)
        for rel in sorted(by_file):
            print(f"  {rel}")
            for msg in sorted(set(by_file[rel])):
                print(f"      - {msg}")
        return 1

    print(f"OK: {scanned} files respect the core <- app <- ui layering")
    return 0


if __name__ == "__main__":
    sys.exit(main())
