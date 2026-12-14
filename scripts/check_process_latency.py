#!/usr/bin/env python3
"""A5 门禁：只记录 Analyse（analyzeBatch）的耗时，超 10ms 经 LogBus 告警。

A5 原先覆盖余票回包全流程与候补回包流程；按最新需求收窄为：只对
Analyse（analyzeBatch）本身计时，解析、选行、快照补齐与候补流程都不挂钩。

本门禁锁定：
  1. ProcessLatencyGuard 默认阈值 10ms，且经 LogBus::post() 告警；
  2. 守卫位于 queryTicketReply() 的解析之后、analyzeBatch() 之前，
     且与分析调用同处 `if (!parsed.isEmpty())` 作用域；
  3. 候补流程不再引入 ProcessLatencyGuard；
  4. 运行时用例覆盖「超阈值告警、未超不刷屏」两侧。

Run:  python scripts/check_process_latency.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def function_body(text: str, header: str) -> str | None:
    m = re.search(header, text)
    if m is None:
        return None
    brace = text.find("{", m.end())
    if brace == -1:
        return None
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    guard_h = strip_comments(
        (root / "include/net/common/processlatency.h").read_text(encoding="utf-8"))
    query = strip_comments((root / "src/net/query/queryticket.cpp").read_text(encoding="utf-8"))
    candidate = strip_comments(
        (root / "src/net/orderflow/candidateflowcontroller.cpp").read_text(encoding="utf-8"))
    tests = (root / "tests/net/net/tst_net.cpp").read_text(encoding="utf-8", errors="replace")

    problems: list[str] = []

    # 1. 守卫默认阈值 10ms，告警走 LogBus，不裸打 stderr。
    if "Threshold(10)" not in guard_h:
        problems.append("processlatency.h: 默认阈值须为 10ms")
    if "m_log.post" not in guard_h:
        problems.append("processlatency.h: 告警必须经 LogBus::post()")
    if not re.search(r"elapsed\s*>=\s*m_threshold", guard_h):
        problems.append("processlatency.h: 仅在达到阈值时告警（未超阈值不刷屏）")

    # 2. Analyse 守卫必须在解析之后、analyzeBatch 之前，且与调用同处一个作用域。
    reply_body = function_body(query, r"void QueryTicket::queryTicketReply\(")
    if reply_body is None:
        problems.append("queryticket.cpp: 找不到 queryTicketReply() 实现")
    else:
        parse_at = reply_body.find("TicketQueryResult::parse")
        analyze_at = reply_body.find("analyzeBatch")
        guard_at = reply_body.find("net::ProcessLatencyGuard")
        if guard_at < 0:
            problems.append("queryticket.cpp: Analyse 缺少 ProcessLatencyGuard")
        elif parse_at >= 0 and guard_at < parse_at:
            problems.append("queryticket.cpp: 守卫只应覆盖 Analyse，不应包含回包解析")
        elif analyze_at >= 0 and guard_at > analyze_at:
            problems.append("queryticket.cpp: 守卫须在 analyzeBatch() 之前构造")
        if analyze_at < 0:
            problems.append("queryticket.cpp: 找不到 analyzeBatch 调用")
        if "Analyse(analyzeBatch)" not in reply_body:
            problems.append("queryticket.cpp: 告警文案缺少可检索的 Analyse 流程名")

        analyze_block = function_body(reply_body, r"if\s*\(\s*!\s*parsed\.isEmpty\(\)\s*\)")
        if analyze_block is None:
            problems.append("queryticket.cpp: 找不到 Analyse 所在的 parsed.isEmpty 分支")
        elif "net::ProcessLatencyGuard" not in analyze_block or "analyzeBatch" not in analyze_block:
            problems.append("queryticket.cpp: 守卫与 analyzeBatch() 必须同处 Analyse 作用域")

    # 3. 候补流程不再挂钩耗时守卫。
    if "ProcessLatencyGuard" in candidate or "processlatency.h" in candidate:
        problems.append("candidateflowcontroller.cpp: 候补流程不应再挂钩 ProcessLatencyGuard")

    # 4. 运行时用例覆盖守卫行为两侧。
    if "processLatencyGuardWarnsOnlyWhenThresholdExceeded" not in tests:
        problems.append("tst_net.cpp: 缺少耗时告警运行时用例")

    if problems:
        print("PROCESS_LATENCY VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: 仅 Analyse(analyzeBatch) 接入 10ms 耗时告警，候补流程未挂钩")
    return 0


if __name__ == "__main__":
    sys.exit(main())
