#!/usr/bin/env python3
"""把「订单/候补两条流程各一份控制器与策略对象」这条边界固定下来。

评审第 16 条（已知 3.3）：两条流程曾靠布尔参数分流，epoch、清理、重试预算与
计时器在 OrderFlowImpl 里各写两遍；net 回调还用 isOrderFlow(State) 硬编码
期望状态，候补入口另有一份手写的状态白名单。修复后：

  * 订单与候补拆成 OrderFlowController / CandidateFlowController 两个控制器，
    共用 FlowController 底座（协议三件套 + 兄弟域依赖 + 失败分流）；
  * 门面 OrderFlowService 只做命令分派与事实事件转译，不再持有任何一轮的状态；
  * 每条流程一个 core::orderflow::FlowStrategy（代次/重试/状态校验/回包包装）；
  * 每条流程一个 FlowEpoch，不再有 FlowEpochs 双槽容器；
  * 期望状态由回包函数声明、由策略对象读取状态机比对；
  * 入口与可重试性由状态机的转移表推导（canBegin/canResume/canRetry）；
  * 重试计时器归策略对象，不在实现类中成对声明。

本门禁扫描 src/include 并禁止这些旧形态回潮；注释与字符串字面量先剥掉，
避免说明文字触发误报。

Run:  python scripts/check_flow_strategy.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# P2-E2：\b 对 '_' 不算边界，m_queryOrderTimer 这类真实成员写法会逃过检查。
# 统一用显式 lookaround (?<![A-Za-z0-9_]) / (?![A-Za-z0-9_])，
# 把下划线也纳入标识符边界。
FORBIDDEN = re.compile(
    r"(?<![A-Za-z0-9_])(?:isOrderFlow|isCandidateFlow|FlowEpochs|m_epochs|beginOrder|beginCandidate|"
    r"isOrderCurrent|isCandidateCurrent|orderRetryTimer|candidateRetryTimer|"
    r"queryOrderTimer|queryCandidateTimer|stopAndDeleteOrderTimer|"
    r"stopAndDeleteCandidateTimer|stopAndDeleteOrderRetryTimer|"
    r"stopAndDeleteCandidateRetryTimer|stopAndDeleteRetryTimers)\s*\("
    r"|(?<![A-Za-z0-9_])(?:FlowEpochs|m_epochs|orderRetryTimer|candidateRetryTimer|"
    r"queryOrderTimer|queryCandidateTimer|m_queryOrderTimer|m_queryCandidateTimer|"
    r"m_orderRetryTimer|m_candidateRetryTimer)(?![A-Za-z0-9_])"
    r"|candidateFlow\s*\.\s*state\s*\(\s*\)\s*!=\s*CandidateFlow"
)
HANDLE_CHECK = re.compile(r"(?<![A-Za-z0-9_])handle(?:Order|Candidate)Check\s*\(")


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
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def top_level_arg_count(code: str, open_pos: int) -> int:
    """数出 call(...) 的顶层实参个数；空参数算 0。"""
    depth = 0
    i = open_pos
    while i < len(code):
        c = code[i]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                inner = code[open_pos + 1:i]
                if not inner.strip():
                    return 0
                count, inner_depth, quote = 1, 0, ""
                j = 0
                while j < len(inner):
                    ch = inner[j]
                    if quote:
                        if ch == "\\":
                            j += 2
                            continue
                        if ch == quote:
                            quote = ""
                    elif ch in ('"', "'"):
                        quote = ch
                    elif ch in "([{":
                        inner_depth += 1
                    elif ch in ")]}":
                        inner_depth -= 1
                    elif ch == "," and inner_depth == 0:
                        count += 1
                    j += 1
                return count
        i += 1
    return -1


def statement_prefix(code: str, pos: int) -> str:
    """取调用点之前、同一句语句里的内容（用于判断结果有没有被接收）。"""
    i = pos - 1
    while i >= 0 and code[i] not in ";{}":
        i -= 1
    return code[i + 1:pos]


def check_failure_decision(code: str) -> list[tuple[int, str]]:
    """失败判定必须被接住，不能丢在地上。

    handle*Check 返回的是"这一步该怎么走"的判定（继续 / 延迟 / 失败）。
    丢掉它就等于把"重试预算耗尽"这类终态永远留在半路上：状态机停在
    WaitingQueue 之类的中间态，isBusy 恒真，计时器继续发请求，用户也没法
    再启动一轮。判定必须交回 applyEvent()。
    """
    findings: list[tuple[int, str]] = []
    for match in HANDLE_CHECK.finditer(code):
        prefix = statement_prefix(code, match.start())
        # 函数声明与定义本身不是"调用"：返回类型写在前面，没有赋值可查。
        if prefix.rstrip().endswith("::") or "std::optional" in prefix:
            continue
        if "=" not in prefix:
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, "handle*Check result must be captured and applied"))
    return findings


def check_single_inflight_retry(code: str) -> list[tuple[int, str]]:
    """B6：失败分流进入重试前必须撤销轮询表，避免双计时器并跑。"""
    findings: list[tuple[int, str]] = []
    m = re.search(r"FlowController::classifyCheckFailure\s*\([^;{]*\)\s*\{", code, re.DOTALL)
    if m is None:
        return findings  # 文件级门禁在 main() 里单独校验函数存在
    brace = code.find("{", m.end() - 1)
    depth = 0
    end = brace
    for i in range(brace, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                end = i + 1
                break
    body = code[brace:end]
    schedule = body.find("scheduleRetry(")
    stop = body.find("stopPollTimer()")
    if schedule != -1 and (stop == -1 or stop > schedule):
        lineno = code[:m.start()].count("\n") + 1
        findings.append((lineno, "classifyCheckFailure must stopPollTimer() before scheduleRetry()"))
    return findings


def check_text(text: str) -> list[tuple[int, str, str]]:
    findings: list[tuple[int, str, str]] = []
    code = strip_code(text)
    for lineno, line in enumerate(code.splitlines(), 1):
        if FORBIDDEN.search(line):
            findings.append((lineno, "legacy per-flow hardcode", line.strip()))
    for match in HANDLE_CHECK.finditer(code):
        open_pos = match.end() - 1
        count = top_level_arg_count(code, open_pos)
        if count != 3:
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, f"handle*Check must take 3 args, got {count}",
                             match.group(0).strip()))
    for lineno, reason in check_failure_decision(code):
        findings.append((lineno, reason, "handle*Check"))
    for lineno, reason in check_single_inflight_retry(code):
        findings.append((lineno, reason, "classifyCheckFailure"))
    return findings


def selftest() -> bool:
    bad = [
        "if (!isOrderFlow(OrderFlowCheckingUser)) return;",
        "core::orderflow::FlowEpochs m_epochs;",
        "QTimer *orderRetryTimer = nullptr;",
        "QTimer *queryCandidateTimer = nullptr;",
        "stopAndDeleteRetryTimers();",
        "stopAndDeleteOrderTimer();",
        "if (candidateFlow.state() != CandidateFlowIdle) return;",
        'handleOrderCheck(check, flowkeys::kRetryCheckUser, std::nullopt, _("step"));',
        "(void)handleOrderCheck(check, flowkeys::kRetryWaitOrder, _(\"step\"));",
        "handleOrderCheck(check, flowkeys::kRetryWaitOrder, _(\"step\"));",
        "FlowController::CheckDecision FlowController::classifyCheckFailure("
        "FlowStrategy &strategy, FlowContext &context, const ReplyResult &check, "
        "const char *stageKey, bool retryable, const QString &stageName, "
        "const std::function<void()> &retryAction)\n{\n"
        "    strategy.scheduleRetry(100, retryAction);\n"
        "    return CheckDecision::Defer;\n}\n",
    ]
    good = [
        'if (!m_orderStrategy.expect(OrderFlowCheckingUser, "checkUser")) return;',
        "core::orderflow::FlowStrategy m_candidateStrategy;",
        "m_orderStrategy.stopRetry();",
        "m_candidateStrategy.stopPollTimer();",
        "if (!candidateFlow.canBegin() && !candidateFlow.canResume()) return;",
        'const auto decision = handleCandidateCheck(check, flowkeys::kRetryCheckFace, _("step"));',
        'const auto decision = handleOrderCheck(check, flowkeys::kRetryWaitOrder, _("step"));',
        "applyEvent(decision.value_or(core::orderflow::OrderEvent::Failed));",
        "FlowController::CheckDecision FlowController::classifyCheckFailure("
        "FlowStrategy &strategy, FlowContext &context, const ReplyResult &check, "
        "const char *stageKey, bool retryable, const QString &stageName, "
        "const std::function<void()> &retryAction)\n{\n"
        "    strategy.stopPollTimer();\n"
        "    strategy.scheduleRetry(100, retryAction);\n"
        "    return CheckDecision::Defer;\n}\n",
        "// isOrderFlow 已删除。",
    ]
    ok = True
    for snippet in bad:
        if not check_text(snippet):
            print(f"SELFTEST: missed legacy hardcode: {snippet}")
            ok = False
    for snippet in good:
        if check_text(snippet):
            print(f"SELFTEST: false positive: {snippet}")
            ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    header = (root / "include/net/orderflow/orderflowcontroller.h").read_text(encoding="utf-8")
    for member in ("FlowStrategy m_strategy", "core::orderflow::OrderFlow m_flow",
                   "core::orderflow::OrderContext m_context"):
        if member not in header:
            print(f"FAIL: orderflowcontroller.h must declare '{member}'")
            return 1

    candidate_header = (root / "include/net/orderflow/candidateflowcontroller.h").read_text(encoding="utf-8")
    for member in ("FlowStrategy m_strategy", "core::orderflow::CandidateFlow m_flow",
                   "core::orderflow::CandidateContext m_context"):
        if member not in candidate_header:
            print(f"FAIL: candidateflowcontroller.h must declare '{member}'")
            return 1

    # B6：失败分流函数必须存在且先停轮询表再排重试；只扫全仓容易在文件
    # 被删/改名时静默放行，这里单独锁住权威文件。
    flow_base = root / "src/net/orderflow/flowcontroller.cpp"
    if not flow_base.is_file():
        print("FAIL: src/net/orderflow/flowcontroller.cpp 缺失")
        return 1
    flow_code = strip_code(flow_base.read_text(encoding="utf-8", errors="replace"))
    if "FlowController::classifyCheckFailure" not in flow_code:
        print("FAIL: flowcontroller.cpp 缺少 classifyCheckFailure()")
        return 1
    for lineno, reason in check_single_inflight_retry(flow_code):
        print(f"FAIL: flowcontroller.cpp:{lineno} {reason}")
        return 1

    # 门面不得再持有两条流程的状态机/上下文/轮次暂存：
    # 订单与候补已经拆成两个控制器，门面只做命令分派与事实事件转译。
    facade = (root / "include/net/orderflow/orderflowimpl.h").read_text(encoding="utf-8")
    for forbidden in ("OrderFlow orderFlow", "CandidateFlow candidateFlow",
                      "FlowContext orderContext", "FlowContext candidateContext",
                      "OrderRoundState", "CandidateRoundState"):
        if forbidden in facade:
            print(f"FAIL: orderflowimpl.h must not own '{forbidden}' "
                  f"(per-flow state belongs to its own controller)")
            return 1

    violations: list[tuple[str, int, str, str]] = []
    scanned = 0
    for base in ("src", "include"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            rel = path.relative_to(root).as_posix()
            scanned += 1
            for lineno, kind, line in check_text(
                path.read_text(encoding="utf-8", errors="replace")
            ):
                violations.append((rel, lineno, kind, line))

    if violations:
        print(f"FLOW STRATEGY VIOLATIONS ({len(violations)}) across {scanned} files\n")
        for rel, lineno, kind, line in violations:
            print(f"  {rel}:{lineno} [{kind}] {line}")
        return 1

    print(f"OK: {scanned} files keep per-flow strategy objects and state-machine edges")
    return 0


if __name__ == "__main__":
    sys.exit(main())
