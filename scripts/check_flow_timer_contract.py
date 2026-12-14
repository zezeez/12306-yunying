#!/usr/bin/env python3
"""M4 门禁：FlowTimer 回调期自毁契约在接口、实现与调用侧都成立。

评审 M4 指出的风险：FlowStrategy 在定时器自己的超时回调里 stopRetry() 删除
定时器；当前之所以不崩，只依赖两个未写进接口的巧合——QtFlowTimer 先把
m_action 移出成员再调用，且内层 QTimer 用 deleteLater 回收。任何新实现或
未来小改动（回调后记日志、重置状态）都会变成 UAF。

本门禁锁定：
  1. flow_timer.h 明确写出「回调期间允许销毁本对象，回调返回后不得再碰成员」；
  2. QtFlowTimer::onTimeout 先移出 action，调用之后再无成员访问；
  3. FlowStrategy 超时回调不再同步 stopRetry()，而是移入延后析构队列；
  4. 回调中销毁定时器的运行时用例存在。

Run:  python scripts/check_flow_timer_contract.py [--root DIR]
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

    timer_h = (root / "include/core/orderflow/flow_timer.h").read_text(encoding="utf-8")
    strategy_h = strip_comments((root / "include/core/orderflow/flow_strategy.h").read_text(encoding="utf-8"))
    strategy = strip_comments((root / "src/core/orderflow/flow_strategy.cpp").read_text(encoding="utf-8"))
    qt = strip_comments((root / "src/net/orderflow/qt_flow_timer.cpp").read_text(encoding="utf-8"))
    tests = (root / "tests/net/net/tst_net.cpp").read_text(encoding="utf-8", errors="replace")

    problems: list[str] = []

    if "回调期间允许销毁本对象" not in timer_h or "action 返回后不得再" not in timer_h:
        problems.append("flow_timer.h: 缺少回调期自毁契约的接口注释")

    body = function_body(qt, r"void QtFlowTimer::onTimeout\(\)")
    if body is None:
        problems.append("qt_flow_timer.cpp: 找不到 onTimeout() 实现")
    else:
        move_at = body.find("std::move(m_action)")
        call_at = body.find("action();")
        if move_at < 0 or call_at < 0 or move_at > call_at:
            problems.append("qt_flow_timer.cpp: action 必须先从 m_action 移出再调用")
        else:
            tail = body[call_at + len("action();"):]
            if re.search(r"\bm_[A-Za-z_]", tail) or re.search(
                    r"\b(?:stop|start|active|scheduleOneShot|startRepeating)\s*\(", tail):
                problems.append("qt_flow_timer.cpp: action() 返回后不得再访问成员")

    if "m_retiredTimers" not in strategy_h:
        problems.append("flow_strategy.h: 缺少延后析构队列 m_retiredTimers")
    timeout_lambda = strategy[strategy.find("const auto onTimeout"):]
    timeout_lambda = timeout_lambda[:timeout_lambda.find("m_retryTimer->scheduleOneShot")]
    if "m_retiredTimers.push_back" not in timeout_lambda:
        problems.append("flow_strategy.cpp: 超时回调须把计时器移入延后析构队列")
    if "stopRetry()" in timeout_lambda:
        problems.append("flow_strategy.cpp: 超时回调不得同步 stopRetry() 删除自身计时器")
    if "flowTimerCanBeDestroyedInsideItsOwnCallback" not in tests:
        problems.append("tst_net.cpp: 缺少回调中销毁定时器的运行时用例")

    if problems:
        print("FLOW_TIMER_CONTRACT VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: FlowTimer 回调期自毁契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
