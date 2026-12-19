#!/usr/bin/env python3
"""守住「分析在回包线程完成，GUI 只消费结果」这条边界。

抢票模式下每秒一轮查询，上千行车次的候选/选车分析若留在 GUI 线程，
表格与进度条会卡顿。现在约定：

  * 界面发起查询时把选择、配置与代次冻结成 AnalysisRequest 值快照，
    随查询命令投递到网络线程；
  * net 层在同一次回包解析里补齐车次行，直接调用唯一的 analyzeBatch() 入口，
    并把「回包 + 可预订行 + 分析事实」作为 TicketQueryAnalysis 一条信号送回 GUI；
  * GUI 不再为了拿分析结果另发通知，只按代次丢弃迟到结果并渲染/投递动作；
  * 候选流程本来就在网络线程，也共用同一个 analyzeBatch() 入口。

本门禁扫描 src/app、src/net 与契约的关键实现，禁止分析调用回流到界面。
注释与字符串先剥掉，避免说明文字触发误报。

Run:  python scripts/check_analysis_thread.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

DIRECT_ANALYSIS_RE = re.compile(
    r"\bcore\s*::\s*analysis\s*::\s*"
    r"(?:analyze|analyzeCandidate|analyzeSingleTrain|analyzeBatch)\s*\(")

PRESENTER = "src/app/presentation/querypresenter.cpp"
MAINWINDOW = "src/app/shell/mainwindow.cpp"
QUERY_TICKET = "src/net/query/queryticket.cpp"
QUERY_CONTRACT = "include/net/contracts/iqueryservice.h"
NET_CANDIDATE = "src/net/orderflow/candidateflowcontroller_replies.cpp"
BATCH_IMPL = "src/core/selection/analysis_batch.cpp"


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
                out.append(nxt)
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
            out.append("\n" if c == "\n" else " ")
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
            out.append(" ")
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def function_body(code: str, signature: str, next_signature: str) -> str:
    start = code.find(signature)
    if start < 0:
        return ""
    if not next_signature:
        return code[start:]
    end = code.find(next_signature, start + len(signature))
    return code[start:end if end > 0 else len(code)]


def selftest() -> bool:
    ok = True
    bad = [
        "const auto r = core::analysis::analyze(snapshot);",
        "core::analysis::analyzeCandidate(snapshot, date, seatTypes, trains);",
        "const auto r = core::analysis::analyzeBatch(request);",
    ]
    good = [
        "// core::analysis::analyze(snapshot) 只应在 net 回包时出现",
    ]
    for snippet in bad:
        if not DIRECT_ANALYSIS_RE.search(strip_code(snippet)):
            print(f"SELFTEST: missed direct analysis call: {snippet}")
            ok = False
    for snippet in good:
        if DIRECT_ANALYSIS_RE.search(strip_code(snippet)):
            print(f"SELFTEST: false positive: {snippet}")
            ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser(description="检查分析是否在回包线程完成")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[str] = []
    app_root = root / "src" / "app"
    for path in sorted(app_root.rglob("*")):
        if path.suffix not in (".cpp", ".h", ".hpp"):
            continue
        code = strip_code(path.read_text(encoding="utf-8", errors="replace"))
        for m in DIRECT_ANALYSIS_RE.finditer(code):
            lineno = code[:m.start()].count("\n") + 1
            violations.append(f"{path.relative_to(root).as_posix()}:{lineno} "
                              "GUI-side code must not call analysis; net replies analyze it")

    presenter = root / PRESENTER
    if not presenter.is_file():
        violations.append(f"{PRESENTER} is missing")
    else:
        code = strip_code(presenter.read_text(encoding="utf-8", errors="replace"))
        if "onTicketAnalysisReady" not in code:
            violations.append("presenter must consume onTicketAnalysisReady()")
        if "m_analysisGeneration" not in code:
            violations.append("presenter must drop stale results by generation")
        # 收敛后 presenter 不再 post 下单/候补命令：命令由 net 回包线程
        # 经 flowCommandsReady 直接执行。presenter 只消费分析结果做渲染/文案。
        for banned in ("m_executor->post", "submitFromQuery", "candidateEntry",
                       "addCandidateSeatType", "restartMidStationQuery"):
            if banned in code:
                violations.append(f"presenter must not dispatch order commands ({banned}); "
                                  "net thread does it via flowCommandsReady")

    mainwindow = root / MAINWINDOW
    if not mainwindow.is_file():
        violations.append(f"{MAINWINDOW} is missing")
    else:
        code = strip_code(mainwindow.read_text(encoding="utf-8", errors="replace"))
        on_query = function_body(code, "void MainWindow::queryTicket()", "bool MainWindow::isTicketFlowBusy")
        # A1：冻结动作收进纯构建器；窗口调用它即视为在发请求前冻结了请求。
        if "app::buildQueryRequest(" not in on_query:
            violations.append("MainWindow must freeze AnalysisRequest via buildQueryRequest()")
        # 评审 #11：代次登记从 queryTicket() 内联挪到构造期注入控制器 genSink；
        # 守护的契约不变——presenter 必须收到 beginRound 产出的代次。
        if "setGenSink" not in code or "setAnalysisGeneration" not in code:
            violations.append("MainWindow must wire presenter.setAnalysisGeneration into the "
                              "query controller genSink")
        if "ticketAnalysisReady" not in code or "Qt::QueuedConnection" not in code:
            violations.append("ticketAnalysisReady must be queued to the GUI thread")

    query = root / QUERY_TICKET
    if not query.is_file():
        violations.append(f"{QUERY_TICKET} is missing")
    else:
        code = strip_code(query.read_text(encoding="utf-8", errors="replace"))
        reply = function_body(code, "void QueryTicket::queryTicketReply", "void QueryTicket::queryTrainStopStation")
        if "analyzeBatch" not in reply:
            violations.append("queryTicketReply must analyze the reply before emitting")
        if "emit ticketAnalysisReady" not in reply:
            violations.append("queryTicketReply must publish TicketQueryAnalysis")
        if "buildFlowCommands(analysis, ctx->input)" not in reply:
            violations.append("queryTicketReply must build flow commands from the frozen input")
        if "emit flowCommandsReady" not in reply:
            violations.append("queryTicketReply must publish flow commands on the net thread")
        if "ticketQueryResultReceived" in code:
            violations.append("raw result signal must be replaced by the analyzed result")

    contract = root / QUERY_CONTRACT
    if not contract.is_file():
        violations.append(f"{QUERY_CONTRACT} is missing")
    else:
        code = contract.read_text(encoding="utf-8", errors="replace")
        if "queryTicket(const core::analysis::AnalysisRequest &input)" not in code:
            violations.append("IQueryService::queryTicket must take the frozen AnalysisRequest")
        if "ticketAnalysisReady(const core::analysis::TicketQueryAnalysis &analysis)" not in code:
            violations.append("IQueryService must publish TicketQueryAnalysis")

    candidate = root / NET_CANDIDATE
    if not candidate.is_file():
        violations.append(f"{NET_CANDIDATE} is missing")
    elif "analyzeBatch" not in strip_code(candidate.read_text(encoding="utf-8", errors="replace")):
        violations.append("candidate flow must share the analyzeBatch() entry point")

    impl = root / BATCH_IMPL
    if not impl.is_file():
        violations.append(f"{BATCH_IMPL} is missing")
    else:
        code = strip_code(impl.read_text(encoding="utf-8", errors="replace"))
        if "analyze(" not in code or "analyzeCandidate(" not in code:
            violations.append("analyzeBatch() must delegate to both analysis entries")

    if violations:
        print(f"ANALYSIS THREAD VIOLATIONS ({len(violations)})\n")
        for item in violations:
            print(f"  {item}")
        return 1

    print("OK: reply is analyzed on the net thread; GUI only consumes the value result")
    return 0


if __name__ == "__main__":
    sys.exit(main())
