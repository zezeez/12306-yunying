#!/usr/bin/env python3
"""守住「分析输入是纯值快照、同一事实只有一条回写路径」这条边界（M7）。

历史问题：

  * SelectionContext 里有两个 std::function（isTrainFrozen / addCandidateSeatType），
    一个查界面/网络活表，一个直接改调用方上下文；同一份快照的结果依赖外部状态，
    算法不可重放也不可并行，回调还可能捕获 UI 对象跨线程投递。
  * analyzeCandidate() 一边回调写回，一边把结果放进 CandidateResult::discoveredSeatTypes，
    调用方必须同时处理两条路径，漏掉一条就出现"内存一个值、下游另一个值"。

现在的约定：

  * SelectionContext 只有值；冻结车次是 QSet<TrainIdentifyKey> 快照；
  * core 里没有写回通道，发现的席别只由 CandidateResult 返回；
  * 调用方在分析结束后统一提交 discoveredSeatTypes。

本门禁扫描 src/include，禁止回调形态回潮，并对四个关键调用点做正向检查。
注释与字符串字面量先剥掉，避免说明文字触发误报。

Run:  python scripts/check_analysis_purity.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

PURE_FILES = (
    "include/core/selection/selection_context.h",
    "src/core/selection/analysis.cpp",
    "src/core/selection/train_selector.cpp",
)

# 这些名字一旦以"给上下文赋回调"的形态出现，就说明副作用回潮。
CALLBACK_ASSIGN_RE = re.compile(
    r"\b(?:isTrainFrozen|addCandidateSeatType|recordCandidateSeatType)\s*=")
CALLBACK_DECL_RE = re.compile(
    r"\bstd::function\s*<[^>]*>\s*(?:isTrainFrozen|addCandidateSeatType|recordCandidateSeatType)\b")

FROZEN_FIELD_RE = re.compile(r"QSet\s*<\s*TrainIdentifyKey\s*>\s+frozenTrains\s*;")
FROZEN_READ_RE = re.compile(r"frozenTrains\s*\.\s*contains\s*\(")
DISCOVERED_RETURN_RE = re.compile(r"result\s*\.\s*discoveredSeatTypes\s*\.\s*append\s*\(")

CALLERS = {
    # 冻结车次的唯一权威已收归网络侧：QueryTicket 在回包分析前从 FrozenTrain
    # 取快照填进 SelectionContext；界面不再持有 m_frozenTrains 镜像。
    "src/net/query/queryticket.cpp": (
        # M5 把共享袋字段收成访问器：同时接受旧的字段写法与新的调用写法。
        r"frozenTrain(?:\(\))?\.snapshot\s*\(",
        r"\.frozenTrains\s*=\s*frozenTrains",
        r"=\s*sessionData\.passenger(?:s\(\))?",
        r"\.allPassengers\s*=\s*passengers",
    ),
    # 收敛后 discoveredSeatTypes 的消费者从 presenter 移到 core 的纯函数：
    # buildFlowCommands 在回包线程把发现的席别打包进 FlowCommands，由 NetworkStack
    # 统一投递给订单流。仍只有一条回写路径，只是位置从 GUI 改到网络线程。
    "src/core/selection/analysis_batch.cpp": (
        r"\.discoveredSeatTypes",
        r"candidateSeatTypes\s*=",
    ),
    "src/net/orderflow/candidateflowcontroller_replies.cpp": (
        r"candidateResult\s*\.\s*discoveredSeatTypes",
        r"allSeatType\s*\.\s*append\s*\(",
    ),
    "src/net/query/midstation.cpp": (r"\.frozenTrains\s*=\s*[^;]*snapshot\s*\(",),
}

# 界面侧若重新引入冻结车次镜像，就是双权限回潮：直接判失败。
FORBIDDEN_IN_UI = {
    "src/app/shell/mainwindow.cpp": (
        r"m_frozenTrains",
        r"m_passengers",
        r"\.allPassengers\s*=",
    ),
}


def strip_code(text: str) -> str:
    """去掉注释与字符串，只留可判定的代码。"""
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


def selftest() -> bool:
    ok = True
    bad = [
        "ctx.isTrainFrozen = [this](const core::TrainIdentifyKey &k) { return false; };",
        "selection.addCandidateSeatType = [this](QChar code) { ledger.append(code); };",
        "std::function<void(QChar)> addCandidateSeatType;",
    ]
    good = [
        "const auto frozen = m_state.frozenTrain.snapshot();",
        "for (QChar code : candidateResult.discoveredSeatTypes) { ledger.append(code); }",
        "const QVector<QChar> codes = result.discoveredSeatTypes;",
        "virtual void addCandidateSeatType(QChar code) = 0;",
    ]
    for snippet in bad:
        code = strip_code(snippet)
        if not (CALLBACK_ASSIGN_RE.search(code) or CALLBACK_DECL_RE.search(code)):
            print(f"SELFTEST: missed callback shape: {snippet}")
            ok = False
    for snippet in good:
        code = strip_code(snippet)
        if CALLBACK_ASSIGN_RE.search(code) or CALLBACK_DECL_RE.search(code):
            print(f"SELFTEST: false positive: {snippet}")
            ok = False
    if not FROZEN_FIELD_RE.search("QSet<TrainIdentifyKey> frozenTrains;"):
        print("SELFTEST: missed frozen value set")
        ok = False
    if not DISCOVERED_RETURN_RE.search("result.discoveredSeatTypes.append(code);"):
        print("SELFTEST: missed discovered seat fact")
        ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser(description="检查分析快照无副作用")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[tuple[str, int, str]] = []

    for base in ("src", "include"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            rel = path.relative_to(root).as_posix()
            code = strip_code(path.read_text(encoding="utf-8", errors="replace"))
            for lineno, _ in [(code[:m.start()].count("\n") + 1, m)
                              for m in CALLBACK_ASSIGN_RE.finditer(code)]:
                violations.append((rel, lineno, "analysis context must be a pure value "
                                                "snapshot; no write-back callback"))
            for m in CALLBACK_DECL_RE.finditer(code):
                lineno = code[:m.start()].count("\n") + 1
                violations.append((rel, lineno, "the analysis callback is retired; "
                                                "return facts in AnalysisResult"))

    for rel in PURE_FILES:
        path = root / rel
        if not path.is_file():
            violations.append((rel, 1, "core analysis file is missing"))
            continue
        code = strip_code(path.read_text(encoding="utf-8", errors="replace"))
        if "selection_context.h" in rel:
            if not FROZEN_FIELD_RE.search(code):
                violations.append((rel, 1, "SelectionContext needs a "
                                           "QSet<TrainIdentifyKey> frozenTrains value set"))
            if not FROZEN_READ_RE.search(code):
                violations.append((rel, 1, "trainFrozen() must read the frozen value set"))
        if "analysis.cpp" in rel and not DISCOVERED_RETURN_RE.search(code):
            violations.append((rel, 1, "analyzeCandidate() must return discovered seat "
                                       "types in CandidateResult"))

    for rel, patterns in CALLERS.items():
        path = root / rel
        if not path.is_file():
            violations.append((rel, 1, "analysis caller is missing"))
            continue
        code = strip_code(path.read_text(encoding="utf-8", errors="replace"))
        for pattern in patterns:
            if not re.search(pattern, code):
                violations.append((rel, 1, f"missing analysis input commit: {pattern}"))

    for rel, patterns in FORBIDDEN_IN_UI.items():
        path = root / rel
        if not path.is_file():
            continue
        code = strip_code(path.read_text(encoding="utf-8", errors="replace"))
        for pattern in patterns:
            if re.search(pattern, code):
                violations.append((rel, 1, f"UI must not mirror network-authoritative "
                                          f"state: {pattern}"))

    if violations:
        print(f"ANALYSIS PURITY VIOLATIONS ({len(violations)})\n")
        for rel, lineno, reason in violations:
            print(f"  {rel}:{lineno} {reason}")
        return 1

    print("OK: analysis input is a pure value snapshot and discovered facts have one write path")
    return 0


if __name__ == "__main__":
    sys.exit(main())
