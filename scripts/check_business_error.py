#!/usr/bin/env python3
"""A8 门禁：业务错误分类集中在单一函数，文案匹配不得散落。

12306 回包目前只有 status=false + 中文 messages，没有稳定的数字错误码字段，
因此「优先错误码」暂不可实施。但必须保证文案判定集中在
FlowController::classifyBusinessReply() 一处：任何回包函数若散落
contains("重新登录"/"系统忙") 之类的判断，服务端改文案时就要改多处，
且无法统一记录命中日志。

Run:  python scripts/check_business_error.py [--root DIR]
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

    base = strip_comments((root / "src/net/orderflow/flowcontroller.cpp").read_text(encoding="utf-8"))
    replies = [
        strip_comments((root / "src/net/orderflow/orderflowcontroller_replies.cpp").read_text(encoding="utf-8")),
        strip_comments((root / "src/net/orderflow/candidateflowcontroller_replies.cpp").read_text(encoding="utf-8")),
    ]

    problems: list[str] = []

    # 分类函数的四类判定必须在位。
    pos = base.find("FlowController::classifyBusinessReply")
    if pos == -1:
        problems.append("flowcontroller.cpp: 缺少 classifyBusinessReply() 实现")
        body = ""
    else:
        brace = base.find("{", pos)
        body = base[brace:base.find("\n}", brace) + 2]
        for marker in ("SessionExpired", "Transient", "BusinessRejected"):
            if marker not in body:
                problems.append(f"classifyBusinessReply: 缺少 {marker} 分类分支")

    # 回包函数不得散落文案子串判定。
    forbidden = ("重新登录", "登陆状态", "系统忙", "稍后再试", "未查询到订单结果")
    for src, name in zip(replies, ("orderflowcontroller_replies.cpp", "candidateflowcontroller_replies.cpp")):
        for token in forbidden:
            if f'contains(_("{token}"))' in src:
                problems.append(f"{name}: 文案判定「{token}」应收敛到 classifyBusinessReply()")

    if problems:
        print("BUSINESS_ERROR VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 业务错误分类集中在 classifyBusinessReply()，文案判定未散落")
    return 0


if __name__ == "__main__":
    sys.exit(main())
