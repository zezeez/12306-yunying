#!/usr/bin/env python3
"""A2/T9 门禁：查询轮代次与单飞占位的顺序契约。

报告 A2 的根因是「一轮查询的身份」由多个对象分别推进。当前代码已把代次
收敛到 QuerySessionController（M3），并把「同步占位 → 推进代次」的顺序固定
在 MainWindow::queryTicket()。本门禁把这条顺序契约变成可机械检查的规则：

1. 单飞名额由 QuerySessionController 自己的原子量持有：beginRound() 内先于
   advance()/genSink 占位，失败返回 0；settle/abortRound 对称归还；
2. MainWindow 只在 generation != 0 时才投递查询，且不得直调 net 层的
   tryBeginTicketQuery()/isTicketQueryInFlight()（A2 边界）；
3. 推进代次只用 QuerySessionController::beginRound/expireWatchdog/stopRound，
   不得在别处出现裸 ++m_generation；
4. presenter 用 analysis.generation 判定迟到回包（不得移除代次过滤）。

Run:  python scripts/check_query_generation.py [--root DIR]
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

    mw = strip_comments((root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8"))
    qsc_cpp = strip_comments((root / "src/app/controllers/querysessioncontroller.cpp").read_text(encoding="utf-8"))
    qsc_h = strip_comments((root / "include/app/controllers/querysessioncontroller.h").read_text(encoding="utf-8"))
    presenter = strip_comments((root / "src/app/presentation/querypresenter.cpp").read_text(encoding="utf-8"))
    iface = strip_comments((root / "include/net/contracts/iqueryservice.h").read_text(encoding="utf-8"))
    passenger_iface = strip_comments(
        (root / "include/net/contracts/ipassengerservice.h").read_text(encoding="utf-8"))
    queryticket = strip_comments((root / "src/net/query/queryticket.cpp").read_text(encoding="utf-8"))
    passengerservice = strip_comments(
        (root / "src/net/query/passengerservice.cpp").read_text(encoding="utf-8"))
    queryticket_h = strip_comments((root / "include/net/query/queryticket.h").read_text(encoding="utf-8"))
    builder_h = (root / "include/app/controllers/queryrequestbuilder.h").read_text(encoding="utf-8")
    flows_tests = (root / "tests/app/tst_flows.cpp").read_text(encoding="utf-8", errors="replace")

    problems: list[str] = []

    # A1：查询请求组装必须收进纯函数，MainWindow 只负责控件读取与 UI 副作用。
    if "buildQueryRequest" not in builder_h:
        problems.append("queryrequestbuilder.h: 缺少纯函数 buildQueryRequest()")
    if "app::buildQueryRequest(" not in mw:
        problems.append("mainwindow.cpp: queryTicket() 未调用纯构建器")
    if "core::analysis::AnalysisRequest input;" in mw:
        problems.append("mainwindow.cpp: 不得在窗口类里内联构造 AnalysisRequest")
    if "queryRequestBuilderFreezesConfigAndSelection" not in flows_tests:
        problems.append("tst_flows.cpp: 缺少请求构建器的纯逻辑用例")

    # M2：查询失败与乘车人提示必须拆成两个信号，GUI 只能对前者 settle/清忙态。
    if "void queryFailed(quint64 generation" not in iface:
        problems.append("iqueryservice.h: 缺少带 generation 的 queryFailed 信号")
    if "void passengerNotice(" not in passenger_iface:
        problems.append("ipassengerservice.h: 缺少 passengerNotice 信号（乘车人提示已拆到独立子域）")
    if "void infoMessage(" in iface:
        problems.append("iqueryservice.h: 不得保留混用语义的 infoMessage 信号")
    if "emit infoMessage(" in queryticket:
        problems.append("queryticket.cpp: 不得再 emit 混用语义的 infoMessage")
    if "emit queryFailed(" not in queryticket or "emit passengerNotice(" not in passengerservice:
        problems.append("queryticket.cpp/passengerservice.cpp: 查询失败与乘车人提示须分别 emit 对应信号")
    failed_emits = re.findall(r"emit queryFailed\(([\s\S]{0,120}?)\);", queryticket)
    if any(not arg.strip().startswith("ctx->input.generation") for arg in failed_emits):
        problems.append("queryticket.cpp: 每条 queryFailed 都必须携带 ctx->input.generation（F10）")
    notice_at = mw.find("&IPassengerService::passengerNotice")
    if notice_at < 0:
        problems.append("mainwindow.cpp: 缺少 passengerNotice 连接")
    else:
        notice_body = mw[notice_at:notice_at + 500]
        if "settle()" in notice_body or "setQueryBusy" in notice_body:
            problems.append("mainwindow.cpp: passengerNotice 处理器不得停看门狗或清查询忙态")
    failed_at = mw.find("&IQueryService::queryFailed")
    if failed_at < 0:
        problems.append("mainwindow.cpp: 缺少 queryFailed 连接")
    else:
        failed_body = mw[failed_at:failed_at + 900]
        guard_at = failed_body.find("if (!m_querySession.settle(generation))")
        busy_at = failed_body.find("setQueryBusy(false)")
        # 校验分支本身就调用 settle(generation)；不再允许无条件 settle()。
        if guard_at < 0 or busy_at < 0 or guard_at >= busy_at or "m_querySession.settle();" in failed_body:
            problems.append(
                "mainwindow.cpp: queryFailed 须先用 settle(generation) 校验身份，再清查询忙态（F10）"
            )
    if "bool QuerySessionController::settle(quint64 generation)" not in qsc_cpp:
        problems.append("querysessioncontroller.cpp: 缺少带代次身份的 settle(generation)（F10）")
    if "bool settle(quint64 generation)" not in qsc_h:
        problems.append("querysessioncontroller.h: 缺少 settle(quint64) 声明（F10）")

    # A6：请求身份只由 shared_ptr 唯一确定；死成员与重复 token 不变式都已删除。
    for stale in ("m_pendingAnalysis", "m_nextTicketToken", "quint64 token = 0"):
        if stale in queryticket_h or stale in queryticket:
            problems.append(f"queryticket: 仍残留冗余身份/死成员 {stale}")
    if "active->token != ctx->token" in queryticket:
        problems.append("queryticket.cpp: 不得再维护与 shared_ptr 身份重复的 token 校验")

    # 1. 控制器 beginRound() 内：占位必须先于 advance()（advance 推进代次并调 genSink）。
    qsc_body = re.search(r"quint64 QuerySessionController::beginRound\(\)\s*\{([\s\S]{0,600}?)\n\}", qsc_cpp)
    if qsc_body is None:
        problems.append("querysessioncontroller.cpp: 缺少 beginRound() 无参实现")
    else:
        body = qsc_body.group(1)
        claim_at = body.find("tryClaim()")
        advance_at = body.find("advance(")
        if claim_at == -1:
            problems.append("querysessioncontroller.cpp: beginRound() 必须调用 tryClaim() 同步占位")
        elif advance_at != -1 and claim_at > advance_at:
            problems.append("querysessioncontroller.cpp: 占位必须先于 advance()（代次推进）")
        if "return 0" not in body:
            problems.append("querysessioncontroller.cpp: 占位失败须返回 0")
        if "m_watchdog->start()" not in body:
            problems.append("querysessioncontroller.cpp: beginRound() 成功后须启动看门狗")

    # A2：单飞名额由 app 侧统一 SingleFlight 持有，GUI 不得直调 net 对象占位。
    if "core::flow::SingleFlight m_flight" not in qsc_h:
        problems.append("querysessioncontroller.h: 单飞名额须由 core::flow::SingleFlight 持有")
    for method in ("abortRound", "settle"):
        m = re.search(
            rf"[\w:<>]+ QuerySessionController::{method}\(\)\s*\{{([\s\S]{{0,700}}?)\n\}}",
            qsc_cpp,
        )
        if m is None or "releaseClaim()" not in m.group(1):
            problems.append(f"querysessioncontroller.cpp: {method}() 须对称归还单飞名额")
    for direct in ("tryBeginTicketQuery", "isTicketQueryInFlight"):
        if direct in mw:
            problems.append(f"mainwindow.cpp: A2 边界禁止 GUI 直调 net 层 {direct}()")
    if "名额未归还前第二次 beginRound" not in flows_tests:
        problems.append("tst_flows.cpp: 缺少 app 侧单飞名额归还/重入用例")
    # MainWindow：用 beginRound() 的返回值守卫，generation != 0 才投递查询。
    begin = re.search(r"m_querySession\.beginRound\(\)", mw)
    if begin is None:
        problems.append("mainwindow.cpp: 查询入口须调用 m_querySession.beginRound()")
    else:
        tail = mw[begin.end():begin.end() + 1200]
        if "app::buildQueryRequest(" not in tail or "generation, grabbing" not in tail:
            problems.append("mainwindow.cpp: 查询快照须经构建器带上 beginRound 返回的 generation")
        post = tail.find("m_executor->post")
        guard = tail.find("generation != 0")
        if post != -1 and (guard == -1 or guard > post):
            problems.append("mainwindow.cpp: generation != 0 守卫须在投递查询之前（先占位再发请求）")
    # genSink 把代次登记到 presenter（原 MainWindow 内联逻辑，现由窗口注入）。
    if "setGenSink" not in mw or "setAnalysisGeneration" not in mw:
        problems.append("mainwindow.cpp: 须把 presenter 的 setAnalysisGeneration 注入控制器 genSink")

    # 2. 代次推进的唯一生产者是 advance()。
    # 旧实现用 replace("++m_generation", "", 3) 抹掉前三处再检查剩余，
    # 等于允许最多 3 处裸自增（GATES-2）。改为结构检查：
    #   - advance() 方法体内必须恰好 1 处 ++m_generation；
    #   - 全文件其余任何位置都不得出现 ++m_generation / m_generation++。
    for method in ("beginRound", "expireWatchdog", "stopRound", "advance", "abortRound"):
        if f"QuerySessionController::{method}" not in qsc_cpp:
            problems.append(f"querysessioncontroller.cpp: 缺少 {method}() 实现")
    advance_body = re.search(
        r"quint64 QuerySessionController::advance\(\)\s*\{([\s\S]{0,400}?)\n\}", qsc_cpp
    )
    if advance_body is None:
        problems.append("querysessioncontroller.cpp: 无法定位 advance() 方法体")
    else:
        n_in_advance = len(re.findall(r"m_generation\.begin\(\)", advance_body.group(1)))
        if n_in_advance != 1:
            problems.append(
                f"querysessioncontroller.cpp: advance() 内统一代次推进须恰好 1 处（当前 {n_in_advance}）"
            )
        # 把 advance() 方法体整段剔除后再数，任何残留裸自增都判违规。
        outside = qsc_cpp.replace(advance_body.group(0), "", 1)
        if re.search(r"\+\+\s*m_generation|m_generation\s*\+\+|m_generation\.begin\(\)", outside):
            problems.append(
                "querysessioncontroller.cpp: advance() 之外出现裸代次自增，"
                "必须统一调用 advance()"
            )
    if "m_generation" not in qsc_h or "accepts" not in qsc_h:
        problems.append("querysessioncontroller.h: 代次状态与 accepts() 判定须保留")

    # 3. presenter 只按控制器登记的代次做等值过滤，禁止第二份计数器自增。
    if "analysis.generation != m_analysisGeneration.value()" not in presenter:
        problems.append("querypresenter.cpp: 必须按控制器登记的当前代次等值过滤")
    if "m_analysisGeneration.set(analysis.generation + 1)" in presenter:
        problems.append("querypresenter.cpp: 禁止 presenter 自行自增代次（唯一所有者是 QuerySessionController）")

    if problems:
        print("QUERY_GENERATION VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 查询代次单一生产者 + 占位先于推进 + 迟到回包过滤契约成立")
    return 0


if __name__ == "__main__":
    sys.exit(main())
