#!/usr/bin/env python3
"""守住「分析不在 GUI 线程跑」这条边界（M8）。

抢票模式下每秒一轮查询，上千行车次的候选/选车分析若留在 GUI 线程，
表格与进度条会卡顿。现在约定：

  * app 层（界面线程）只把选择、配置与车次行冻结成 AnalysisRequest 值快照，
    通过 NetworkExecutor::post() 把 analyzeBatch() 作为一条命令投递到网络线程；
  * 结果以 AnalysisOutcome 值对象经 QueuedConnection 回到界面线程，
    并按 generation 丢弃迟到的旧结果；
  * net 层本来就在网络线程，也走同一个 analyzeBatch() 入口，算法只有一份先后/短路规则。

本门禁扫描 src/app 与 src/net 的关键实现，禁止 app 直接调用细粒度算法。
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
    r"\bcore\s*::\s*analysis\s*::\s*(?:analyze|analyzeCandidate|analyzeSingleTrain)\s*\(")

PRESENTER = "src/app/presentation/querypresenter.cpp"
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
    ]
    good = [
        "const auto r = core::analysis::analyzeBatch(request);",
        "// core::analysis::analyze(snapshot) 只应在 net 线程的命令里出现",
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
    ap = argparse.ArgumentParser(description="检查分析命令是否离开 GUI 线程")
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
                              "GUI-side code must post analyzeBatch() to the net thread")

    presenter = root / PRESENTER
    if not presenter.is_file():
        violations.append(f"{PRESENTER} is missing")
    else:
        code = strip_code(presenter.read_text(encoding="utf-8", errors="replace"))
        on_data = function_body(code, "void QueryPresenter::onTicketData",
                                "void QueryPresenter::onAnalysisOutcome")
        if "m_executor->post" not in on_data or "analyzeBatch" not in on_data:
            violations.append("onTicketData must post analyzeBatch() via NetworkExecutor")
        on_outcome = function_body(code, "void QueryPresenter::onAnalysisOutcome", "")
        if "m_analysisGeneration" not in on_outcome:
            violations.append("onAnalysisOutcome must drop stale results by generation")
        if "Qt::QueuedConnection" not in code:
            violations.append("analysis outcome must come back with QueuedConnection")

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

    print("OK: analysis runs as a net-thread command and results return as values")
    return 0


if __name__ == "__main__":
    sys.exit(main())
