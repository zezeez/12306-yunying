#!/usr/bin/env python3
"""禁止把「一轮流程的暂存」塞回跨流程共享的 SessionData。

评审第 15 条（3.4/3.6）：SessionData 曾同时被订单、候补、支付、查票读写，
submitTicketInfo 被提交流程整体覆盖，是第 2 条「查询结果落进已开始订单」的
结构性根因。修复后每轮数据归 orderContext / candidateContext 所有；本门禁
把这条边界固定下来，防止有人为了省事再往 SessionData 加一份共享暂存：

  * SessionData 不得再出现 submitTicketInfo / candidateInfo / 提交令牌字段；
  * 除 core/session 的 SessionData 定义外，生产代码不得经 SessionData 访问
    submitTicketInfo / candidateInfo / repeatSubmitToken 等提交暂存；
  * PayClient / QueryTicket 不得再持有 SessionData 并要求它提供提交令牌，
    令牌必须经 IPayService::setSubmitToken / setSubmitTokenProvider 显式注入。

注释与字符串字面量在扫描前剥掉，避免说明文字触发误报。

Run:  python scripts/check_session_scratch.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# 属于「一轮流程」而非「会话」的字段。它们只能出现在 FlowContext 里。
SCRATCH_FIELDS = (
    "submitTicketInfo",
    "candidateInfo",
    "repeatSubmitToken",
    "purposeCodes",
    "trainLocation",
    "keyCheckIsChange",
    "leftTicketStr",
    "submitRuntime",
)

# 经 SessionData 访问这些字段的写法（无论用哪个局部变量名，抓 `->字段`/`.字段`
#  preceded by a SessionData-typed receiver is hard; 改为抓成员名本身在 net 层
#  通过 session 接收器的写法）。
RE_SESSION_SCRATCH = re.compile(
    r"\b(?:sessionData|m_session|sd|session|m_sessionData)\s*(?:->|\.)\s*(?:"
    + "|".join(SCRATCH_FIELDS)
    + r")\b"
)

# SessionData 定义里的字段声明：类型或字段名命中任何一种暂存名即违规。
RE_SCRATCH_DECL = re.compile(
    r"^\s*(?:struct\s+)?(?:\w+\s+)*(?:"
    + "|".join(SCRATCH_FIELDS)
    + r")\s*(?:[A-Za-z_]\w*)?\s*;"
)


def strip_code(text: str) -> str:
    """去掉注释与字符串/字符字面量，保留换行以维持行号。"""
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
    return "".join(c for c in out)


def check_text(text: str, *, in_session_header: bool) -> list[tuple[int, str, str]]:
    findings: list[tuple[int, str, str]] = []
    code = strip_code(text)
    for lineno, line in enumerate(code.splitlines(), 1):
        if in_session_header and RE_SCRATCH_DECL.match(line):
            findings.append((lineno, "per-round scratch field in SessionData", line.strip()))
            continue
        if RE_SESSION_SCRATCH.search(line):
            findings.append((lineno, "per-round scratch accessed through SessionData",
                             line.strip()))
    return findings


def selftest() -> bool:
    bad_session = [
        "struct SubmitTicketInfo submitTicketInfo;",
        "CandidateInfo candidateInfo;",
        "QString repeatSubmitToken;",
    ]
    good_session = [
        "QHash<QString, QString> staCode;",
        "QVector<PassengerInfo> passenger;",
        "QString apptk;",
        "// SubmitTicketInfo 已删除。",
    ]
    bad_access = [
        "param.put(_(\"REPEAT_SUBMIT_TOKEN\"), m_session.repeatSubmitToken);",
        "if (!sessionData.submitTicketInfo.isEmpty()) {}",
        "sd->candidateInfo.diffDateTrain.clear();",
    ]
    good_access = [
        "param.put(_(\"REPEAT_SUBMIT_TOKEN\"), m_submitToken);",
        "orderContext.submitRuntime.repeatSubmitToken",
        "candidateContext.candidateInfo.diffDateTrain.clear();",
        "m_pay.setSubmitToken(orderRuntime().repeatSubmitToken);",
    ]
    ok = True
    for snippet in bad_session:
        if not check_text(snippet, in_session_header=True):
            print(f"SELFTEST: missed SessionData field: {snippet}")
            ok = False
    for snippet in good_session:
        if check_text(snippet, in_session_header=True):
            print(f"SELFTEST: false positive SessionData field: {snippet}")
            ok = False
    for snippet in bad_access:
        if not check_text(snippet, in_session_header=False):
            print(f"SELFTEST: missed shared scratch access: {snippet}")
            ok = False
    for snippet in good_access:
        if check_text(snippet, in_session_header=False):
            print(f"SELFTEST: false positive shared scratch access: {snippet}")
            ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[tuple[str, int, str, str]] = []
    scanned = 0
    for base in ("src", "include"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            rel = path.relative_to(root).as_posix()
            in_session_header = rel == "include/core/session/sessiondata.h"
            scanned += 1
            for lineno, kind, line in check_text(
                path.read_text(encoding="utf-8", errors="replace"),
                in_session_header=in_session_header,
            ):
                violations.append((rel, lineno, kind, line))

    if violations:
        print(f"SESSION SCRATCH VIOLATIONS ({len(violations)}) across {scanned} files\n")
        for rel, lineno, kind, line in violations:
            print(f"  {rel}:{lineno} [{kind}] {line}")
        return 1

    if scanned == 0:
        print("FAIL: 扫描范围为空（root 下无 src/ 或 include/ 源文件）")
        return 1
    print(f"OK: {scanned} files keep per-round scratch out of SessionData")
    return 0


if __name__ == "__main__":
    sys.exit(main())
