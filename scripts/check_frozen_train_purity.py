#!/usr/bin/env python3
"""冻结车次表边界门禁：锁定评审 finding 8 的修复契约。

core::FrozenTrain 必须是纯值类型：不继承 QObject、不带 QTimer、不发死信号。
1Hz 超时推进由 net 层的 NetworkStack 定时器驱动，写入口收口在
QueryProtocolState::addFrozenTrain()/tickFrozenTrains()，并在表从空变为非空时
经注入回调启动计时器；shutdown 必须显式停表。

用法：
    python scripts/check_frozen_train_purity.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def main() -> int:
    ap = argparse.ArgumentParser(description="检查冻结车次表的纯值与 net 驱动契约")
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()

    header = strip_comments((root / "include/core/domain/frozentrain.h").read_text(encoding="utf-8"))
    source = strip_comments((root / "src/core/domain/frozentrain.cpp").read_text(encoding="utf-8"))
    state = strip_comments((root / "include/net/query/queryprotocolstate.h").read_text(encoding="utf-8"))
    stack = strip_comments((root / "src/net/networkstack.cpp").read_text(encoding="utf-8"))
    order = strip_comments((root / "src/net/orderflow/orderflowcontroller.cpp").read_text(encoding="utf-8"))

    problems: list[str] = []

    # --- core 侧：纯值表 ---
    for banned in ("QObject", "Q_OBJECT", "QTimer", "signals:", "frozenChanged"):
        for label, code in (("frozentrain.h", header), ("frozentrain.cpp", source)):
            if banned in code:
                problems.append(f"{label}: core 的冻结表不得含 {banned}")
    if not re.search(r"\bbool\s+tick\s*\(\s*QList<core::TrainIdentifyKey>\s*\*\s*removed", header):
        problems.append("frozentrain.h: tick() 须提供调用方传入的已移除车次传出参数")
    if "bool FrozenTrain::tick(QList<core::TrainIdentifyKey> *removed)" not in source:
        problems.append("frozentrain.cpp: 缺少 bool FrozenTrain::tick(removed) 实现")
    if "removed->append(it.key())" not in source:
        problems.append("frozentrain.cpp: tick() 须回填已移除车次")
    if not re.search(r"\bbool\s+addFrozenTrain\s*\(", header):
        problems.append("frozentrain.h: addFrozenTrain() 须返回是否从空表变为非空")

    # --- net 侧：写入口收口 + 计时器归属 ---
    if "mutableFrozenTrain" in state:
        problems.append("queryprotocolstate.h: 不得暴露 mutableFrozenTrain()，写入必须走收口 API")
    for required in ("setFrozenTimerStarter", "tickFrozenTrains", "m_frozenTimerStarter",
                     "m_frozenTrain.tick(&removed)", "if (!removed.isEmpty())"):
        if required not in state:
            problems.append(f"queryprotocolstate.h: 缺少 {required}")
    tick_body = re.search(r"bool tickFrozenTrains\(\)\s*\{([\s\S]*?)\n    \}", state)
    if tick_body is not None and tick_body.group(1).find("notifyFrozenChanged()") < tick_body.group(1).find("if (!removed.isEmpty())"):
        problems.append("queryprotocolstate.h: tickFrozenTrains 须仅在 removed 非空时广播")
    for required in ("new QTimer(this)", "setFrozenTimerStarter", "tickFrozenTrains()",
                     "m_frozenTimer->stop()"):
        if required not in stack:
            problems.append(f"networkstack.cpp: 缺少 {required}（计时器须归 net 层且 shutdown 停表）")
    if "m_state.addFrozenTrain(" not in order:
        problems.append("orderflowcontroller.cpp: 冻结动作须经 QueryProtocolState::addFrozenTrain()")

    if problems:
        print("FROZEN_TRAIN_PURITY VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: FrozenTrain 是纯值表，计时器与写入口归 net 层")
    return 0


if __name__ == "__main__":
    sys.exit(main())
