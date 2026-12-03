#!/usr/bin/env python3
"""禁止生产代码绕过 ConfigStore 直接写 ConfigData 模型。

H6 之后 ConfigStore::setValue() 是约定的唯一写入口，但"约定"挡不住
`UserConfig &uc = cfg->getUserConfig(); uc.staFromCode = ...` 这类直写：
模型被改了、磁盘和快照的时机却由调用方自己负责。本门禁把这件事变成机器
可检的违规：

  * src/core/config/ 与 src/core/session/ 是模型与绑定表的所在地，唯一允许直接写字段的地方；
  * tests/ 可以构造用于断言的 ConfigData 夹具，不参与扫描；
  * 其余生产代码必须走 ConfigStore::setValue()，真正没有配置键的运行期
    派生量走 ConfigData 上的显式方法（如 setStationCodes()）。

检测三类写法：
  1. 非 const 的 ConfigData 子结构引用/参数（拿到它就能随意写）；
  2. 经 getUserConfig()/getUserLoginInfo()/getGrabTicketSetting() 的写入；
  3. 经公开成员 userConfig/grabSetting/... 的写入。

Run:  python scripts/check_config_writes.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path

STRUCTS = (
    "UserConfig", "UserLoginInfo", "GrabTicketSetting",
    "GeneralSetting", "CandidateSetting", "NotifySetting", "PaySetting",
)
GETTERS = ("getUserConfig", "getUserLoginInfo", "getGrabTicketSetting")
MEMBERS = (
    "userConfig", "loginInfo", "grabSetting",
    "generalSetting", "candidateSetting", "notifySetting", "paySetting",
)

# 写操作：赋值（排除 ==/!=/<=/>=）与常见容器变更方法。
WRITE = r"(?:(?<![=!<>])=\s*(?!=)|\.(?:swap|append|clear|insert|remove|push_back|prepend|replace)\s*\()"

RE_REF = re.compile(
    r"\b(?:" + "|".join(STRUCTS) + r")\s*&\s*[A-Za-z_]\w*"
)
RE_GETTER_WRITE = re.compile(
    r"\b(?:" + "|".join(GETTERS) + r")\s*\(\s*\)\s*\.\s*[A-Za-z_]\w*.*?" + WRITE
)
RE_MEMBER_WRITE = re.compile(
    r"(?:->|\.)\s*(?:" + "|".join(MEMBERS) + r")\s*\.\s*[A-Za-z_]\w*.*?" + WRITE
)
# 站点三字码是运行期派生量，生产代码只允许经 setStationCodes() 修改。
RE_DERIVED_WRITE = re.compile(
    r"\.\s*(?:staFromCode|staToCode)\s*" + WRITE
)


def strip_code(text: str) -> str:
    """去掉注释与字符串/字符字面量，保留换行以维持行号。"""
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


def check_text(text: str) -> list[tuple[int, str, str]]:
    findings: list[tuple[int, str, str]] = []
    for lineno, line in enumerate(strip_code(text).splitlines(), 1):
        mutable_ref = any(
            not re.search(r"\bconst\s*$", line[:m.start()])
            for m in RE_REF.finditer(line)
        )
        if mutable_ref:
            findings.append((lineno, "non-const config struct reference", line.strip()))
            continue
        if RE_GETTER_WRITE.search(line):
            findings.append((lineno, "write through config getter", line.strip()))
            continue
        if RE_MEMBER_WRITE.search(line):
            findings.append((lineno, "write through public config member", line.strip()))
            continue
        if RE_DERIVED_WRITE.search(line):
            findings.append((lineno, "write to derived station code", line.strip()))
    return findings


def selftest() -> bool:
    bad = [
        "UserConfig &uc = cfg->getUserConfig();",
        "cfg->getUserConfig().staFromCode = code;",
        "(*m_config).grabSetting.frozenSeconds = 4;",
        "uc.staToCode.swap(uc.staFromCode);",
    ]
    good = [
        "const UserConfig &uc = cfg->getUserConfig();",
        "cfg->setStationCodes(from, to);",
        "store.setValue(kGrabSettingFrozenSeconds, 4);",
        "if (uc.staFromCode.isEmpty()) { return; }",
        "// cfg->getUserConfig().staFromCode = legacy;",
    ]
    ok = True
    for snippet in bad:
        if not check_text(snippet):
            print(f"SELFTEST: missed violation: {snippet}")
            ok = False
    for snippet in good:
        if check_text(snippet):
            print(f"SELFTEST: false positive: {snippet}")
            ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[tuple[str, int, str, str]] = []
    scanned = 0
    for base in ("src", "include"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            rel = path.relative_to(root).as_posix()
            if rel.startswith(("src/core/config/", "src/core/session/",
                               "include/core/config/", "include/core/session/")):
                continue  # 模型与绑定表本身
            scanned += 1
            for lineno, kind, line in check_text(path.read_text(encoding="utf-8", errors="replace")):
                violations.append((rel, lineno, kind, line))

    if violations:
        print(f"CONFIG WRITE VIOLATIONS ({len(violations)}) across {scanned} files\n")
        for rel, lineno, kind, line in violations:
            print(f"  {rel}:{lineno}  {kind}")
            print(f"      {line}")
        print("\nUse ConfigStore::setValue() or an explicit ConfigData runtime setter.")
        return 1

    print(f"OK: {scanned} files keep config writes behind ConfigStore")
    return 0


if __name__ == "__main__":
    sys.exit(main())
