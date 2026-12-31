#!/usr/bin/env python3
"""守住新一轮评审 N18/N30/N28/N31/N62/N34/N36 的会话生命周期契约。

N18/N30：QR 取码退避不得用未追踪的 QTimer::singleShot；必须成员定时器 +
         轮次/状态校验，并在 beginRound/logout/终态/取消轮询/取码成功处停表。
N31/N62：终态失败是唯一出口且必须有类别与非空文案；回包里失败文案不得再
         重复 emit loginMessage；web/logout 失败必须写 failureDetail。
N28：注销/登录失效是完整会话拆卸点——停抓票 + 停订单/候补流程。
N34：订单终态/stopAndReset 清上下文（REPEAT_SUBMIT_TOKEN 不跨账号）。
N36：SessionData 有 clearSessionState/clearPassengers；注销/失效/乘车人回包
     入口先清旧数据。

用法：python scripts/check_session_lifecycle.py [--root DIR]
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

    client_raw = (root / "src/net/login/loginclient.cpp").read_text(encoding="utf-8")
    client = strip_comments(client_raw)
    h = (root / "include/net/login/loginclient.h").read_text(encoding="utf-8")

    # N18/N30：不得再有未追踪 singleShot(RetryQr)，必须成员定时器 + serial 校验。
    if "QTimer::singleShot" in client and "RetryQr" in client:
        problems.append("loginclient.cpp: 仍用未追踪的 QTimer::singleShot 排 RetryQr（N18/N30）")
    if "m_qrRetryTimer" not in h or "core::flow::RoundToken m_qrRetry" not in h:
        problems.append("loginclient.h: 缺成员取码退避定时器/serial（N18/N30）")
    if "isStaleRound(m_qrRetry.value())" not in client:
        problems.append("loginclient.cpp: 取码重试回调未校验轮次 serial（N18/N30）")
    for sig in ("void LoginClient::beginRound", "void LoginClient::logout"):
        body = function_body(client, sig)
        if "cancelQrRetry()" not in body:
            problems.append(f"loginclient.cpp {sig}: 未停取码退避定时器（N18/N30）")

    # N31/N62：终态兜底 + 回包去重。
    terminal = ""
    m = re.search(r"setTerminalHandler\(\[this\]\(LoginFlowState state,[\s\S]{0,1200}?\n    \}\);", client)
    if m is None:
        problems.append("loginclient.cpp: 找不到终态钩子（N31/N62）")
    else:
        terminal = m.group(0)
        if "failureDetail.isEmpty()" not in terminal:
            problems.append("loginclient.cpp 终态钩子: 失败文案无兜底（N31/N62）")
    for reply in ("uamtkReply", "uamAuthClientReply"):
        body = function_body(client, f"void LoginClient::{reply}")
        if "emit loginMessage" in body:
            problems.append(f"loginclient.cpp {reply}: 失败文案重复 emit loginMessage（N31/N62）")
    for reply in ("webLoginReply", "logoutReply"):
        body = function_body(client, f"void LoginClient::{reply}")
        if "failureDetail" not in body:
            problems.append(f"loginclient.cpp {reply}: 失败未写 failureDetail（N31/N62）")

    # N28 / R2-P0-01：注销/失效拆卸点同时停抓票与订单/候补。
    # stopTicketFlows() 是网络域入口，禁止 GUI 线程直调；必须经 executor->post
    # 投递到网络线程，且会话信号必须显式 QueuedConnection。
    app = strip_comments((root / "src/app/shell/appcontroller.cpp").read_text(encoding="utf-8"))
    for sig in ("ILoginService::logoutSucceeded", "ILoginService::loginStateLost"):
        if sig not in app:
            problems.append(f"appcontroller.cpp: 未连接 {sig}（N28）")
        if re.search(re.escape(sig) + r"[\s\S]{0,160}?Qt::QueuedConnection", app) is None:
            problems.append(f"appcontroller.cpp: {sig} 未显式 Qt::QueuedConnection（R2-P0-01）")
    # 禁止在 GUI 线程直调 m_orderFlow->stopTicketFlows()
    if re.search(r"m_orderFlow\s*->\s*stopTicketFlows\s*\(", app):
        problems.append("appcontroller.cpp: 存在 GUI 线程直调 stopTicketFlows（R2-P0-01）")
    # 必须经 executor->post 投递（闭包内捕获 orderFlow 再调用）
    if re.search(r"m_executor\s*->\s*post\s*\(\s*\[[\s\S]{0,200}?stopTicketFlows\s*\(\s*\)", app) is None:
        problems.append("appcontroller.cpp: stopTicketFlows 未投递到网络线程（R2-P0-01）")

    # N34：订单终态/stopAndReset 清上下文。
    order = strip_comments((root / "src/net/orderflow/orderflowcontroller.cpp").read_text(encoding="utf-8"))
    for sig in ("void OrderFlowController::stopAndReset",
                "void OrderFlowController::onTerminal",
                "bool OrderFlowController::completeOrderSuccess"):
        body = function_body(order, sig)
        if "m_context.clear()" not in body:
            problems.append(f"orderflowcontroller.cpp {sig}: 未清 m_context（N34/M5）")

    # N36：SessionData 清理入口与调用点。
    sd_h = (root / "include/core/session/sessiondata.h").read_text(encoding="utf-8")
    for method in ("clearSessionState", "clearPassengers"):
        if method not in sd_h:
            problems.append(f"sessiondata.h: 缺 {method}()（N36）")
    if "m_session.clearSessionState()" not in client:
        problems.append("loginclient.cpp: 注销/失效未清会话数据（N36）")
    qt = (root / "src/net/query/passengerservice.cpp").read_text(encoding="utf-8")
    qt_body = function_body(strip_comments(qt), "void PassengerService::getPassengerInfoReply")
    if "clearPassengers()" not in qt_body:
        problems.append("passengerservice.cpp: getPassengerInfoReply 入口未清旧乘车人（N36）")

    return problems


def selftest() -> bool:
    probe = "void f() { if (x) { g(); } }"
    if "g();" not in function_body(probe, "void f"):
        return False
    # R2-P0-01：自检新增的线程契约断言本身有效。
    good = "connect(m_login, &ILoginService::logoutSucceeded, this, teardownSession, Qt::QueuedConnection);\n" \
           "m_executor->post([orderFlow = m_orderFlow]() { orderFlow->stopTicketFlows(); });"
    bad = "m_orderFlow->stopTicketFlows();"
    if re.search(r"m_orderFlow\s*->\s*stopTicketFlows\s*\(", good):
        return False
    if re.search(r"m_executor\s*->\s*post\s*\(\s*\[[\s\S]{0,200}?stopTicketFlows\s*\(\s*\)", bad):
        return False
    if re.search(r"m_executor\s*->\s*post\s*\(\s*\[[\s\S]{0,200}?stopTicketFlows\s*\(\s*\)", good) is None:
        return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="校验会话生命周期契约")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = findings(root)
    if problems:
        print(f"SESSION LIFECYCLE VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: QR 定时器/失败事实/注销拆卸/上下文清理契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
