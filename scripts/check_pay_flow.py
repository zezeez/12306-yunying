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
  4. payWebBusinessReply() 不把合法的收银台 HTML 当 JSON 解析。

用法：
    python scripts/check_pay_flow.py
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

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
            # /pay/webBusiness 的正常回包是收银台 HTML；parseJson() 会把它误报成
            # 「非 JSON 响应」并给 EBADREPLY 计数，这里必须用传输层检查。
            code_body = re.sub(r"//[^\n]*", "", body)
            if name == "payWebBusinessReply" and "replyIsOk(" in code_body:
                findings.append((rel, "payWebBusinessReply() parses the HTML cashier page as JSON"))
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
