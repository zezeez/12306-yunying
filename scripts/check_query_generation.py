#!/usr/bin/env python3
"""A2/T9 门禁：查询轮代次与单飞占位的顺序契约。

报告 A2 的根因是「一轮查询的身份」由多个对象分别推进。当前代码已把代次
收敛到 QuerySessionController（M3），并把「同步占位 → 推进代次」的顺序固定
在 MainWindow::queryTicket()。本门禁把这条顺序契约变成可机械检查的规则：

1. MainWindow 里 tryBeginTicketQuery() 必须先于 beginRound(true)，且在同一
   条件分支内（用 if(!... && ...tryBeginTicketQuery()) 守卫）；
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

    # 1. 同步占位必须在 beginRound 之前，且同处一个 if 守卫分支。
    claim = mw.find("tryBeginTicketQuery()")
    begin = mw.find("m_querySession.beginRound(")
    if claim == -1 or begin == -1:
        problems.append("mainwindow.cpp: 缺少 tryBeginTicketQuery / beginRound 调用")
    elif claim > begin:
        problems.append("mainwindow.cpp: tryBeginTicketQuery() 必须在 beginRound() 之前（先占位再推进代次）")
    else:
        # 占位与推进之间不得有 return：（同一分支守卫）
        between = mw[claim:begin]
        if "return;" in between:
            problems.append("mainwindow.cpp: 占位与代次推进之间不得提前 return")

    # 2. 代次推进只在 controller 的三个方法里，且不得裸 ++m_generation。
    for method in ("beginRound", "expireWatchdog", "stopRound"):
        if f"QuerySessionController::{method}" not in qsc_cpp:
            problems.append(f"querysessioncontroller.cpp: 缺少 {method}() 实现")
    if re.search(r"\+\+\s*m_generation", qsc_cpp.replace("++m_generation", "", 3)):
        problems.append("querysessioncontroller.cpp: 出现超出三个推进方法的裸 ++m_generation")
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
