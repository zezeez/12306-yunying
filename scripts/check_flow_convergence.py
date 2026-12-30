#!/usr/bin/env python3
"""收敛门禁：下单/候补/补查命令必须在回包线程闭环，不回 GUI 取快照。

背景：查询回包曾走「回包线程分析 → QueuedConnection 到 GUI presenter →
读选座快照 → post 回网络线程下单」。本门禁锁住收敛后的结构：

1. 界面选择（seatChoices / trainNoMap / requeryMidStation）在查询发起时随
   AnalysisRequest 冻结，不依赖 presenter 的回读回调；
2. buildFlowCommands() 是 core 纯函数，把 outcome + 冻结输入翻译成命令；
3. QueryTicket 在回包线程 emit flowCommandsReady，NetworkStack 用 DirectConnection
   委托 QueryOutcomeCoordinator 在同一网络线程分派订单流命令（评审第 7 条）；
4. presenter 只渲染/文案/终态，不再 post 任何下单/候补/补查命令。

Run:  python scripts/check_flow_convergence.py [--root DIR]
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


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    req_h = strip_comments((root / "include/core/selection/analysis_batch.h").read_text(encoding="utf-8"))
    batch_cpp = strip_comments((root / "src/core/selection/analysis_batch.cpp").read_text(encoding="utf-8"))
    ctx_h = strip_comments((root / "include/core/selection/selection_context.h").read_text(encoding="utf-8"))
    presenter = strip_comments((root / "src/app/presentation/querypresenter.cpp").read_text(encoding="utf-8"))
    presenter_h = strip_comments((root / "include/app/presentation/querypresenter.h").read_text(encoding="utf-8"))
    queryticket = strip_comments((root / "src/net/query/queryticket.cpp").read_text(encoding="utf-8"))
    iface = strip_comments((root / "include/net/contracts/iqueryservice.h").read_text(encoding="utf-8"))
    stack = strip_comments((root / "src/net/networkstack.cpp").read_text(encoding="utf-8"))
    outcome = strip_comments((root / "src/net/query/queryoutcomecoordinator.cpp").read_text(encoding="utf-8"))
    builder = strip_comments((root / "src/app/controllers/queryrequestbuilder.cpp").read_text(encoding="utf-8"))
    mw = strip_comments((root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8"))

    problems: list[str] = []

    # 1. 冻结字段：AnalysisRequest 与 SelectionContext 都要携带界面选择。
    for field in ("QMap<QChar, core::SeatChoice> seatChoices",
                  "QMap<QString, QString> trainNoMap",
                  "bool requeryMidStation"):
        if field not in req_h:
            problems.append(f"analysis_batch.h: AnalysisRequest 缺少冻结字段 {field}")
    if "QMap<QChar, core::SeatChoice> seatChoices" not in ctx_h:
        problems.append("selection_context.h: SelectionContext 缺少 seatChoices")
    if "input.seatChoices = selection.seatChoices" not in builder:
        problems.append("queryrequestbuilder.cpp: 未把 seatChoices 冻结进请求")
    if "input.trainNoMap = selection.trainNoMap" not in builder:
        problems.append("queryrequestbuilder.cpp: 未把 trainNoMap 冻结进请求")
    if "requeryMidStation" not in mw or "m_requeryMidStation = false" not in mw:
        problems.append("mainwindow.cpp: 补查标志未在冻结查询时消费")

    # 2. 纯函数：buildFlowCommands 必须存在，且从 request.seatChoices 取选座。
    if "FlowCommands buildFlowCommands(" not in batch_cpp:
        problems.append("analysis_batch.cpp: 缺少 buildFlowCommands 纯函数")
    if "request.seatChoices.value" not in batch_cpp:
        problems.append("analysis_batch.cpp: 选座必须从冻结的 request.seatChoices 读取")
    if "request.trainNoMap" not in batch_cpp:
        problems.append("analysis_batch.cpp: 补查车次号映射必须从冻结的 request.trainNoMap 读取")

    # 3. 网络线程发布与直连。
    if "void flowCommandsReady(" not in iface:
        problems.append("iqueryservice.h: 缺少 flowCommandsReady 信号")
    if "emit flowCommandsReady(" not in queryticket:
        problems.append("queryticket.cpp: 回包线程未 emit flowCommandsReady")
    if "buildFlowCommands(analysis, ctx->input)" not in queryticket:
        problems.append("queryticket.cpp: 未用冻结的 ctx->input 组装命令")
    if "&IQueryService::flowCommandsReady" not in stack:
        problems.append("networkstack.cpp: 未连接 flowCommandsReady")
    if "Qt::DirectConnection" not in stack or "m_queryOutcome->dispatch(commands)" not in stack:
        problems.append("networkstack.cpp: 命令分派须 DirectConnection 委托 QueryOutcomeCoordinator")
    # 评审第 7 条：组合根只装配，顺序/取消/异常边界集中在 QueryOutcomeCoordinator。
    for cmd in ("addCandidateSeatType", "candidateEntry", "submitFromQuery",
                "m_restarter", "candidateFirst", "runGuarded"):
        if cmd not in outcome:
            problems.append(f"queryoutcomecoordinator.cpp: 命令分派缺少 {cmd}")
    if "deactivate()" not in outcome or "m_queryOutcome->deactivate()" not in stack:
        problems.append("关停时须经 QueryOutcomeCoordinator::deactivate() 作废迟到命令")

    # 4. presenter 不再 post 命令、不再回读界面快照。
    for banned in ("m_executor->post", "submitFromQuery", "candidateEntry",
                   "addCandidateSeatType", "restartMidStationQuery",
                   "m_seatChoiceReader", "m_trainNoMapReader",
                   "setSeatChoiceReader", "setTrainNoMapReader"):
        if banned in presenter or banned in presenter_h:
            problems.append(f"querypresenter: 收敛后不得再出现 {banned}")

    if problems:
        print("FLOW_CONVERGENCE VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 下单/候补/补查命令回包线程闭环，界面只渲染/文案/终态")
    return 0


if __name__ == "__main__":
    sys.exit(main())
