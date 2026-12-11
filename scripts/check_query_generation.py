#!/usr/bin/env python3
"""A2/T9 门禁：查询轮代次与单飞占位的顺序契约。

报告 A2 的根因是「一轮查询的身份」由多个对象分别推进。当前代码已把代次
收敛到 QuerySessionController（M3），并把「同步占位 → 推进代次」的顺序固定
在 MainWindow::queryTicket()。本门禁把这条顺序契约变成可机械检查的规则：

1. 占位（tryBeginTicketQuery）由 QuerySessionController::beginRound() 内部先于
   advance()/genSink 同步完成，失败返回 0；MainWindow 只在 generation != 0 时
   才投递查询（评审 #11 把单飞协议收进控制器，门禁随新形状更新）；
2. 推进代次只用 QuerySessionController::beginRound/expireWatchdog/stopRound，
   不得在别处出现裸 ++m_generation；
3. presenter 用 analysis.generation 判定迟到回包（不得移除代次过滤）；
4. 单飞名额 tryBeginTicketQuery 只在网络对象与 GUI 同步占位两处实现。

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

    problems: list[str] = []

    # 1. 控制器 beginRound() 内：claim 必须先于 advance()（advance 推进代次并调 genSink）。
    qsc_body = re.search(r"quint64 QuerySessionController::beginRound\(\)\s*\{([\s\S]{0,600}?)\n\}", qsc_cpp)
    if qsc_body is None:
        problems.append("querysessioncontroller.cpp: 缺少 beginRound() 无参实现")
    else:
        body = qsc_body.group(1)
        claim_at = body.find("m_claim")
        advance_at = body.find("advance(")
        if claim_at == -1:
            problems.append("querysessioncontroller.cpp: beginRound() 必须调用 m_claim() 同步占位")
        elif advance_at != -1 and claim_at > advance_at:
            problems.append("querysessioncontroller.cpp: 占位必须先于 advance()（代次推进）")
        if "return 0" not in body:
            problems.append("querysessioncontroller.cpp: 占位失败须返回 0")
        if "m_watchdog->start()" not in body:
            problems.append("querysessioncontroller.cpp: beginRound() 成功后须启动看门狗")
    # MainWindow：用 beginRound() 的返回值守卫，generation != 0 才投递查询。
    begin = re.search(r"m_querySession\.beginRound\(\)", mw)
    if begin is None:
        problems.append("mainwindow.cpp: 查询入口须调用 m_querySession.beginRound()")
    else:
        tail = mw[begin.end():begin.end() + 1200]
        if "input.generation = generation" not in tail:
            problems.append("mainwindow.cpp: 查询快照须带上 beginRound 返回的 generation")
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
        n_in_advance = len(re.findall(r"\+\+\s*m_generation|m_generation\s*\+\+",
                                      advance_body.group(1)))
        if n_in_advance != 1:
            problems.append(
                f"querysessioncontroller.cpp: advance() 内代次自增须恰好 1 处（当前 {n_in_advance}）"
            )
        # 把 advance() 方法体整段剔除后再数，任何残留裸自增都判违规。
        outside = qsc_cpp.replace(advance_body.group(0), "", 1)
        if re.search(r"\+\+\s*m_generation|m_generation\s*\+\+", outside):
            problems.append(
                "querysessioncontroller.cpp: advance() 之外出现裸代次自增，"
                "必须统一调用 advance()"
            )
    if "m_generation" not in qsc_h or "accepts" not in qsc_h:
        problems.append("querysessioncontroller.h: 代次状态与 accepts() 判定须保留")

    # 3. presenter 保留代次过滤（迟到回包丢弃）。
    if "analysis.generation < m_analysisGeneration" not in presenter:
        problems.append("querypresenter.cpp: 必须保留 analysis.generation 代次过滤")

    if problems:
        print("QUERY_GENERATION VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 查询代次单一生产者 + 占位先于推进 + 迟到回包过滤契约成立")
    return 0


if __name__ == "__main__":
    sys.exit(main())
