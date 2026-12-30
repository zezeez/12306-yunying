#!/usr/bin/env python3
"""固定第 18 条的语义边界：轮询节奏与按时刻触发互不改写。

旧实现把 EFIXEDTIME（1 秒轮询、15 次后回落）和 grab_fixed_time（按时刻触发）
混在一起：GrabController 拿到 SettingDialog*，在启动抢票/到点触发时把用户的
模式改成 EFIXEDTIME 或 ESHORTINTERVAL 并落盘。修复后：

  * 枚举改名 EFASTINTERVAL（值仍为 4，兼容旧配置），语义只描述轮询节奏；
  * GrabController 只读 ConfigData::grabSetting.grabMode，不持有设置对话框，
    也不写任何配置键；15 次回落只是本轮运行期状态；
  * 抢票设置分区没有模式改写接口，单选按钮只由用户操作；
  * 两个键（grab_mode / grab_fixed_time）互不以对方为前提。

Run:  python scripts/check_grab_mode.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

FORBIDDEN = re.compile(
    r"\b(?:EFIXEDTIME|setQueryTicketMode|isFixedTimeMode|isShortMode|"
    r"isRandomMode|isCustomMode|fixTimeRb|m_fixedModeEntries)\b"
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


def scan_forbidden(text: str, label: str) -> list[str]:
    findings: list[str] = []
    for lineno, line in enumerate(strip_code(text).splitlines(), 1):
        if FORBIDDEN.search(line):
            findings.append(f"{label}:{lineno} legacy mode symbol: {line.strip()}")
    return findings


def selftest() -> bool:
    ok = True
    bad = [
        "m_settings->setQueryTicketMode(EFIXEDTIME);",
        "if (m_settings->isFixedTimeMode()) { m_settings->setQueryTicketMode(ESHORTINTERVAL); }",
        "fixTimeRb->setChecked(true);",
        "++m_fixedModeEntries;",
    ]
    good = [
        "switch (grabSetting.grabMode) { case EFASTINTERVAL: m_interval = 1000; break; }",
        "if (grabSetting.fixedTimeGrab) { m_fixedTimer->start(secs); }",
        "// 旧名 EFIXEDTIME 只作为兼容说明出现。",
    ]
    for snippet in bad:
        if not scan_forbidden(snippet, "test"):
            print(f"SELFTEST: missed legacy symbol: {snippet}")
            ok = False
    for snippet in good:
        if scan_forbidden(snippet, "test"):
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

    violations: list[str] = []
    scanned = 0
    for base in ("src", "include", "tests"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            scanned += 1
            rel = path.relative_to(root).as_posix()
            violations.extend(scan_forbidden(path.read_text(encoding="utf-8", errors="replace"), rel))

    def read(rel: str) -> str:
        path = root / rel
        if not path.exists():
            violations.append(f"{rel}: missing file")
            return ""
        return path.read_text(encoding="utf-8", errors="replace")

    types = strip_code(read("include/core/domain/grab_setting.h"))
    if "EFASTINTERVAL = 4" not in types or "ECUSTOM = 5" not in types:
        violations.append("grab_setting.h must pin EFASTINTERVAL=4 / ECUSTOM=5 for old configs")

    ctl_h = strip_code(read("include/app/presentation/grabcontroller.h"))
    ctl_c = strip_code(read("src/app/presentation/grabcontroller.cpp"))
    if "SettingDialog" in ctl_h or "SettingDialog" in ctl_c:
        violations.append("GrabController must not depend on SettingDialog")
    if "setValue(" in ctl_c or "kGrabSettingGrabMode" in ctl_c:
        violations.append("GrabController must not write grab_mode")
    if "grabSetting.grabMode" not in ctl_c:
        violations.append("GrabController must read grabSetting.grabMode")
    if "m_fastIntervalRounds" not in ctl_c or "m_fastIntervalFallbackNotified" not in ctl_c:
        violations.append("high-frequency fallback must be runtime-only state")

    main_c = strip_code(read("src/app/shell/mainwindow.cpp"))
    pos = main_c.find("new app::GrabController(")
    if pos < 0:
        violations.append("MainWindow must construct GrabController")
    elif "settingDialog" in main_c[pos:pos + 300]:
        violations.append("MainWindow must not inject SettingDialog into GrabController")

    grab_h = read("include/app/views/dialogs/settings/grabsettingspage.h")
    grab_c = read("src/app/views/dialogs/settings/grabsettingspage.cpp")
    if "fastIntervalRb" not in grab_h or "fastIntervalRb" not in grab_c:
        violations.append("grab settings radio must be named fastIntervalRb")
    if "高频模式" not in grab_c or "定时抢票模式(间隔1秒" in grab_c:
        violations.append("grab settings label must describe high-frequency polling, not scheduled trigger")

    # 定时抢票优化独立成组，按平均 RTT 提前首查且未开售只补一次 100ms 延后查询。
    domain = strip_code(read("include/core/domain/grab_setting.h"))
    keys = strip_code(read("include/core/config/config_keys.h"))
    if ("EGRABTIMEOPTIMIZEHALFRTT" not in domain
            or "EGRABTIMEOPTIMIZEQUARTERRTT" not in domain
            or "fixedTimeOptimize" not in domain):
        violations.append("grab_setting.h must define fixedTimeOptimize enum (1/2 and 1/4 RTT)")
    if "kGrabSettingFixedTimeOptimize" not in keys:
        violations.append("config_keys.h must register kGrabSettingFixedTimeOptimize")
    if ('tr("定时抢票优化")' not in grab_c
            or "首次查询提前1/2 RTT" not in grab_c
            or "首次查询提前1/4 RTT" not in grab_c):
        violations.append("grab settings page must build 定时抢票优化 group with 1/2 and 1/4 RTT options")
    if "setToolTip" not in grab_c or "100ms" not in grab_c:
        violations.append("定时抢票优化 group/options must explain RTT lead and 100ms retry via tooltips")
    if "fixedTimeOptimizeLeadMs" not in ctl_c or "kEarlyNotOnSaleRetryMs" not in ctl_c:
        violations.append("GrabController must implement RTT lead and 100ms not-on-sale retry")

    if violations:
        print(f"GRAB MODE VIOLATIONS ({len(violations)}) across {scanned} files\n")
        for item in violations:
            print("  " + item)
        return 1

    print(f"OK: {scanned} files keep polling cadence separate from scheduled trigger")
    return 0


if __name__ == "__main__":
    sys.exit(main())
