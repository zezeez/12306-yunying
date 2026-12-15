#!/usr/bin/env python3
"""守住 N33：终态事实必须被 app 层消费，且决策读本轮冻结配置。

N33 的两个缺陷：
  1. FlowTermination 带出的 category/detail 没有任何 app 消费者：用户看不到
     失败原因，只知道「一直刷但没票」。
  2. 候补失败「要不要停抓票」读的是 m_config 实时配置，用户在流程中途改了
     设置就会让本轮决策前后不一致；应读终止事实自带的冻结快照。

本门禁检查：
  - FlowTermination 携带 const ConfigData 快照字段；
  - 订单/候补两条 onTerminal 在 clear() 之前把快照拷入终止事实；
  - AppController 有 flowFailed 信号，flowTerminated lambda 消费 detail/category
    并发出该信号，候补决策读 termination.config 而非 m_config；
  - MainWindow 把 flowFailed 落到 toast / 日志 / 状态栏三个出口。

用法：python scripts/check_termination_contract.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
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


def body_after(text: str, marker: str) -> str:
    """取 marker 之后第一对花括号的内容（lambda / struct 体）。"""
    idx = text.find(marker)
    if idx < 0:
        return ""
    brace = text.find("{", idx)
    if brace < 0:
        return ""
    depth = 1
    i = brace + 1
    while i < len(text) and depth > 0:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    return text[brace + 1:i - 1]


def function_body(text: str, signature: str) -> str:
    m = re.search(re.escape(signature) + r"\s*\([^)]*\)\s*(?:const\s*)?\{", text)
    if m is None:
        return ""
    start = m.end()
    depth = 1
    i = start
    while i < len(text) and depth > 0:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    return text[start:i - 1]


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    orderflow_h = strip_comments(
        (root / "include/core/orderflow/orderflow.h").read_text(encoding="utf-8"))
    termination = body_after(orderflow_h, "struct FlowTermination")
    if "std::shared_ptr<const ConfigData> config" not in termination:
        problems.append("orderflow.h: FlowTermination 未携带本轮冻结配置快照（N33）")

    for rel, sig, label in (
        ("src/net/orderflow/orderflowcontroller.cpp",
         "void OrderFlowController::onTerminal", "订单"),
        ("src/net/orderflow/candidateflowcontroller.cpp",
         "void CandidateFlowController::onTerminal", "候补"),
    ):
        body = function_body(strip_comments((root / rel).read_text(encoding="utf-8")), sig)
        assigned = body.find("termination.config = m_context.config;")
        cleared = body.find("m_context.clear();")
        if assigned < 0:
            problems.append(f"{rel}: {label}终态未把冻结快照写入终止事实（N33）")
        elif cleared >= 0 and assigned > cleared:
            problems.append(f"{rel}: {label}终态在 clear 之后才拷快照，拿到的是空配置（N33）")

    h = strip_comments((root / "include/app/shell/appcontroller.h").read_text(encoding="utf-8"))
    if "flowFailed" not in h or "FeedbackMessage" not in h:
        problems.append("appcontroller.h: 缺 flowFailed 失败原因信号（N33）")

    app = strip_comments((root / "src/app/shell/appcontroller.cpp").read_text(encoding="utf-8"))
    if "core::FeedbackSeverity severityOf(core::FailureCategory" not in app:
        problems.append("appcontroller.cpp: 缺 category→严重程度纯函数映射（N33）")
    lam = body_after(app, "connect(m_orderFlow, &IOrderFlowService::flowTerminated")
    if not lam:
        problems.append("appcontroller.cpp: 找不到 flowTerminated 消费 lambda（N33）")
    else:
        if "feedback.text = termination.detail" not in lam:
            problems.append("appcontroller.cpp: 未消费 detail 生成用户反馈（N33）")
        if "severityOf(termination.category)" not in lam:
            problems.append("appcontroller.cpp: 未用 category 决定严重程度（N33）")
        if "flowFailed(feedback)" not in lam:
            problems.append("appcontroller.cpp: 未发出 flowFailed（N33）")
        if "termination.config->candidateSetting.onlyCandidate" not in lam:
            problems.append("appcontroller.cpp: 候补失败决策未读冻结快照（N33）")
        if re.search(r"m_config->candidateSetting\.onlyCandidate", lam):
            problems.append("appcontroller.cpp: 候补失败决策仍读实时配置（N33）")

    mw = strip_comments((root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8"))
    mw_lam = body_after(mw, "connect(m_appController, &app::AppController::flowFailed")
    if not mw_lam:
        problems.append("mainwindow.cpp: 未连接 flowFailed（N33）")
    else:
        for token, label in (
            ("showToast(feedback)", "toast"),
            ("statusBar()->showMessage(feedback.text", "状态栏"),
            ("m_logBus->post(feedback.text)", "日志"),
        ):
            if token not in mw_lam:
                problems.append(f"mainwindow.cpp: 失败原因未落{label}（N33）")

    return problems


def selftest() -> bool:
    probe = "struct X { int a; };"
    return body_after(probe, "struct X") == " int a; "


def main() -> int:
    ap = argparse.ArgumentParser(description="校验终态事实消费与冻结配置决策")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = findings(root)
    if problems:
        print(f"TERMINATION CONTRACT VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 失败原因三出口 + 冻结快照决策契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
