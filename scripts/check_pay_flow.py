#!/usr/bin/env python3
"""守住支付流程的状态机形状。

以前 PayClient 的回包函数直接调用下一步请求（queryNoCompleteOrderReply →
payNoCompleteOrder → payOrderInitReply → payCheckNew → payWebBusiness），
步骤顺序只存在于调用链里：没有状态可查、失败各自收尾、迟到回包会推进新一轮，
订单流还得知道 payCheckNew/cpayOrderInit 这些支付内部步骤。

现在状态机是唯一决定「下一步去哪」的地方，本门禁守四条：

  1. PayClient 的 *Reply() 只解析事实并派事件，不直接发下一步请求；
  2. IPayService 不再暴露单步支付动作，只留语义完整的入口；
  3. 订单/候补控制器不驱动支付单步，只发出「订单成功」这一事实；
  4. 正常回包是 HTML 的端点（收银台、支付初始化）只做传输层检查，
     不把合法 text/html 当 JSON 解析——否则误报「非 JSON 响应」、
     误计 EBADREPLY，还会误停支付流程。

用法：
    python scripts/check_pay_flow.py
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# 这些端点的正常回包是 HTML 而非 JSON，回包函数必须只用 checkReplyOk() 做
# 传输层检查。用 replyIsOk()/parseJson() 会把合法 text/html 误判成非 JSON。
HTML_BODY_REPLIES = frozenset({
    "payWebBusinessReply",   # /pay/webBusiness：收银台 HTML
    "payOrderInitReply",     # /payOrder/init：支付初始化 HTML
    "cpayOrderInitReply",    # /afterNatePay/payOrderInit：候补支付初始化 HTML
})

# 这些请求只能出现在状态机边上的动作里，不能出现在回包函数体内。
STEP_REQUESTS = (
    "requestNoCompleteOrder",
    "requestPayNoCompleteOrder",
    "requestPayOrderInit",
    "requestPayCheckNew",
    "requestPayWebBusiness",
    "requestCqueryQueue",
    "requestCpayNoCompleteOrder",
    "requestCpayOrderInit",
    "requestCpayCheck",
)
# 接口上曾经暴露、现在必须收进 PayClient 的单步动作。
STEP_CONTRACT_METHODS = ("getMyPublicIp", "payCheckNew", "cpayOrderInit")

REPLY_RE = re.compile(r"void\s+PayClient::(\w+Reply)\s*\(QNetworkReply\s*\*reply\)\s*\{")


def function_body(text: str, brace_at: int) -> str:
    depth = 0
    for i in range(brace_at, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace_at:i + 1]
    return text[brace_at:]


def check_html_body_replies(text: str) -> list[tuple[int, str]]:
    """HTML 正文端点的回包函数不得把合法 HTML 当 JSON 解析。

    返回 (行号, 原因) 列表。要求函数体内出现 checkReplyOk()，且不得出现
    replyIsOk()/parseJson()；这样既放行 HTML，又保留传输层失败保护。
    """
    findings: list[tuple[int, str]] = []
    for match in REPLY_RE.finditer(text):
        name = match.group(1)
        if name not in HTML_BODY_REPLIES:
            continue
        lineno = text.count("\n", 0, match.start()) + 1
        body = function_body(text, match.end() - 1)
        code = re.sub(r"//[^\n]*", "", body)
        if "checkReplyOk(" not in code:
            findings.append((lineno, f"{name}() 必须用 checkReplyOk() 做传输层检查"))
        if re.search(r"\breplyIsOk\s*\(", code) or re.search(r"\bparseJson\s*\(", code):
            findings.append((lineno, f"{name}() 不得把 HTML 正文当 JSON 解析（replyIsOk/parseJson）"))
    return findings


def check_query_business_guard(text: str) -> list[tuple[int, str]]:
    """PAY-M2/L4：两个查询回包在判「有没有订单」前必须分流业务失败/会话失效。

    否则 status=false / isRelogin 被折成 NoPending，用户误以为无单。
    """
    findings: list[tuple[int, str]] = []
    for name in ("queryNoCompleteOrderReply", "cqueryQueueReply"):
        match = re.search(rf"void\s+PayClient::{name}\s*\(QNetworkReply\s*\*reply\)\s*\{{", text)
        if not match:
            continue
        body = function_body(text, match.end() - 1)
        code = re.sub(r"//[^\n]*", "", body)
        if "rejectQueryBusinessFailure" not in code:
            lineno = text.count("\n", 0, match.start()) + 1
            findings.append((lineno, f"{name}() 必须先调 rejectQueryBusinessFailure 分流业务失败（PAY-M2）"))
    return findings


def check_ip_completed_latch(text: str) -> list[tuple[int, str]]:
    """PAY-H3：payForm 到达后的 IpReady 补发条件必须含 ipCompleted 锁存。

    只看 hasPublicIp() 会在「IP 失败回包先到」时卡死：那个 IpReady 被其他
    状态的自环吞掉后，进入 PayWaitingIp 再无人补发。锁存事实与之解耦。
    """
    findings: list[tuple[int, str]] = []
    for name in ("payCheckNewReply", "cpayCheckReply"):
        match = re.search(rf"void\s+PayClient::{name}\s*\(QNetworkReply\s*\*reply\)\s*\{{", text)
        if not match:
            continue
        body = function_body(text, match.end() - 1)
        code = re.sub(r"//[^\n]*", "", body)
        # 该函数里出现补发IpReady时，条件必须引用 ipCompleted。
        if re.search(r"advance\s*\(\s*PayFlowEvent::IpReady\s*\)", code):
            if "ipCompleted" not in code:
                lineno = text.count("\n", 0, match.start()) + 1
                findings.append((lineno, f"{name}() 补发 IpReady 的条件必须含 ipCompleted 锁存（PAY-H3）"))
    return findings


def selftest() -> bool:
    good = [
        "void PayClient::payOrderInitReply(QNetworkReply *reply) {\n"
        "    const core::ReplyResult c = http().checkReplyOk(reply);\n"
        "    if (!c.isOk()) { fail(c.category, _(\"x\")); return; }\n"
        "    advance(PayFlowEvent::Succeeded);\n}\n",
        "void PayClient::cpayOrderInitReply(QNetworkReply *reply) {\n"
        "    const core::ReplyResult c = http().checkReplyOk(reply);\n"
        "    advance(PayFlowEvent::Succeeded);\n}\n",
    ]
    bad = [
        # 回归：payOrder/init 又用回 replyIsOk（用户这次遇到的 bug）。
        "void PayClient::payOrderInitReply(QNetworkReply *reply) {\n"
        "    QVariantMap varMap;\n"
        "    const core::ReplyResult c = http().replyIsOk(reply, varMap);\n"
        "    if (!c.isOk()) { fail(c.category, _(\"x\")); return; }\n}\n",
        # 回归：候补初始化用回 replyIsOk。
        "void PayClient::cpayOrderInitReply(QNetworkReply *reply) {\n"
        "    QVariantMap varMap;\n"
        "    const core::ReplyResult c = http().replyIsOk(reply, varMap);\n}\n",
        # 回归：收银台 HTML 用回 replyIsOk（原有边界）。
        "void PayClient::payWebBusinessReply(QNetworkReply *reply) {\n"
        "    QVariantMap varMap;\n"
        "    http().replyIsOk(reply, varMap);\n}\n",
        # 漏掉传输层检查：直接 advance，失败也会被当成功。
        "void PayClient::payOrderInitReply(QNetworkReply *reply) {\n"
        "    advance(PayFlowEvent::Succeeded);\n}\n",
    ]
    ip_good = (
        "void PayClient::payCheckNewReply(QNetworkReply *reply) {\n"
        "    if (m_context.ipCompleted || m_context.hasPublicIp()) "
        "advance(PayFlowEvent::IpReady);\n}\n"
    )
    ip_bad = (
        "void PayClient::payCheckNewReply(QNetworkReply *reply) {\n"
        "    if (m_context.hasPublicIp()) advance(PayFlowEvent::IpReady);\n}\n"
    )
    ok = True
    for snippet in good:
        if check_html_body_replies(snippet):
            print(f"SELFTEST: false positive: {snippet}")
            ok = False
    for snippet in bad:
        if not check_html_body_replies(snippet):
            print(f"SELFTEST: missed regression: {snippet}")
            ok = False
    if check_ip_completed_latch(ip_good):
        print("SELFTEST: false positive on ip_completed latch")
        ok = False
    if not check_ip_completed_latch(ip_bad):
        print("SELFTEST: missed ip_completed latch regression")
        ok = False
    q_good = (
        "void PayClient::queryNoCompleteOrderReply(QNetworkReply *reply) {\n"
        "    if (rejectQueryBusinessFailure(varMap, replyCheck, _(\"x\"))) return;\n}\n"
    )
    q_bad = (
        "void PayClient::queryNoCompleteOrderReply(QNetworkReply *reply) {\n"
        "    judgeNoCompleteOrderReply(true, !dbList.isEmpty());\n}\n"
    )
    if check_query_business_guard(q_good):
        print("SELFTEST: false positive on query business guard")
        ok = False
    if not check_query_business_guard(q_bad):
        print("SELFTEST: missed query business guard regression")
        ok = False
    return ok


def findings_for(root: Path) -> list[tuple[str, str]]:
    findings: list[tuple[str, str]] = []

    client = root / "src" / "net" / "pay" / "payclient.cpp"
    if client.exists():
        text = client.read_text(encoding="utf-8", errors="replace")
        rel = client.relative_to(root).as_posix()
        for match in REPLY_RE.finditer(text):
            name = match.group(1)
            body = function_body(text, match.end() - 1)
            for step in STEP_REQUESTS:
                if re.search(rf"\b{step}\s*\(", body):
                    findings.append((rel, f"{name}() calls {step}() directly; dispatch an event"))
            if "http().send(" in body:
                findings.append((rel, f"{name}() sends a request; only machine actions may do that"))
            if not re.search(r"\b(?:advance|fail|publishPaymentPage)\s*\(", body):
                findings.append((rel, f"{name}() neither advances nor fails the payment flow"))
        # HTML 正文端点只能用 checkReplyOk()；parseJson() 会把合法 text/html
        # 误报成「非 JSON 响应」、误计 EBADREPLY，还会误停支付流程。
        for lineno, reason in check_html_body_replies(text):
            findings.append((rel, f"L{lineno}: {reason}"))
        # PAY-H3：IP 失败先到的锁存不能被改回只看 hasPublicIp。
        for lineno, reason in check_ip_completed_latch(text):
            findings.append((rel, f"L{lineno}: {reason}"))
        # PAY-M2/L4：查询回包必须分流业务失败/会话失效。
        for lineno, reason in check_query_business_guard(text):
            findings.append((rel, f"L{lineno}: {reason}"))
    else:
        findings.append(("src/net/pay/payclient.cpp", "missing file"))

    contract = root / "include" / "net" / "contracts" / "ipayservice.h"
    if contract.exists():
        text = contract.read_text(encoding="utf-8", errors="replace")
        for method in STEP_CONTRACT_METHODS:
            if re.search(rf"\bvirtual\s+void\s+{method}\s*\(", text):
                findings.append((contract.relative_to(root).as_posix(),
                                 f"IPayService still exposes the single step {method}()"))
    else:
        findings.append(("include/net/contracts/ipayservice.h", "missing file"))

    controllers = sorted((root / "src" / "net" / "orderflow").glob("*.cpp"))
    for path in controllers:
        text = path.read_text(encoding="utf-8", errors="replace")
        rel = path.relative_to(root).as_posix()
        for method in STEP_CONTRACT_METHODS:
            if re.search(rf"\bm_pay\.{method}\s*\(", text):
                findings.append((rel, f"order flow drives payment step m_pay.{method}()"))

    stack = root / "src" / "net" / "networkstack.cpp"
    if stack.exists():
        text = stack.read_text(encoding="utf-8", errors="replace")
        if re.search(r"\bm_pay->getMyPublicIp\s*\(", text):
            findings.append((stack.relative_to(root).as_posix(),
                             "network stack calls the payment step getMyPublicIp()"))
    return findings


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    findings = findings_for(root)
    if findings:
        print("支付状态机形状门禁不过：")
        for rel, message in findings:
            print(f"  {rel}: {message}")
        print()
        print("回包只派事件；发请求与决定下一步都归 PayFlow 的边动作。")
        return 1
    print("OK: 支付回包不直接发请求，契约与订单流不驱动支付单步")
    return 0


if __name__ == "__main__":
    sys.exit(main())
