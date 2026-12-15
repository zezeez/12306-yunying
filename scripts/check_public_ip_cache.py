#!/usr/bin/env python3
"""守住公网 IP 预热缓存的短路契约。

背景：登录成功后用 STUN 取一次公网 IP（prewarm），此前每笔支付都会再跑一次
STUN——同一个 IP 被反复查询。现在 requestPublicIp() 在缓存有效期内直接复用，
不再重取。本门禁锁住这条不变量，防止回归到「每笔必取」或短路写错：

  1. core/payflow/payflow.h 有正的 TTL 常量 kPublicIpCacheTtlMs 与纯判定函数
     publicIpCacheFresh(ip, fetchedAt, now, ttl)，判定要求 IP 非空、时间戳有效、
     now 不早于取到时刻且未超 TTL（溢出/回拨不命中）；
  2. payclient.h 有 m_warmPublicIpAtMs 时间戳成员；
  3. requestPublicIp() 函数体先调用 publicIpCacheFresh，命中分支跳过
     m_stun.fetch() 并只填 publicIp/ipCompleted 锁存，绝不同步 advance(IpReady)
     （payForm 可能未到，且会在动作里重入状态机）；
  4. onPublicIpReady() 在成功分支记录 m_warmPublicIpAtMs 时间戳。

用法：
    python scripts/check_public_ip_cache.py
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

TTL_NAME = "kPublicIpCacheTtlMs"
PREDICATE = "publicIpCacheFresh"
STAMP_MEMBER = "m_warmPublicIpAtMs"


def function_body(text: str, signature: re.Pattern) -> str | None:
    """按大括号配对抽取函数体；找不到返回 None。"""
    match = signature.search(text)
    if not match:
        return None
    start = text.find("{", match.end() - 1)
    if start < 0:
        return None
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    return text[start:]


REQUEST_RE = re.compile(r"void\s+PayClient::requestPublicIp\s*\(\s*\)")
IP_READY_RE = re.compile(r"void\s+PayClient::onPublicIpReady\s*\(\s*const\s+QString\s*&\s*ip\s*\)")


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", text)


def check_header(text: str) -> list[str]:
    """payflow.h：TTL 常量为正、判定函数四个边界条件齐全。"""
    problems: list[str] = []
    code = strip_comments(text)
    ttl = re.search(r"constexpr\s+qint64\s+" + TTL_NAME + r"\s*=\s*([^;]+);", code)
    if not ttl:
        problems.append("payflow.h: 缺少 kPublicIpCacheTtlMs 常量")
    else:
        expr = ttl.group(1).strip()
        if re.fullmatch(r"\d+", expr) and int(expr) <= 0:
            problems.append("payflow.h: kPublicIpCacheTtlMs 必须为正数")

    pred = function_body(code, re.compile(r"bool\s+" + PREDICATE + r"\s*\("))
    if pred is None:
        problems.append("payflow.h: 缺少 publicIpCacheFresh() 纯判定函数")
    else:
        for needle, why in (
            (r"!\s*ip\.isEmpty\(\)", "IP 非空"),
            (r"fetchedAtMs\s*>\s*0", "时间戳有效"),
            (r"nowMs\s*>=\s*fetchedAtMs", "now 不早于取到时刻（防时钟回拨）"),
            (r"nowMs\s*-\s*fetchedAtMs\s*\)?\s*<\s*ttlMs", "未超 TTL（严格小于）"),
        ):
            if not re.search(needle, pred):
                problems.append(f"payflow.h: publicIpCacheFresh() 缺少「{why}」判定")
    return problems


def check_client_header(text: str) -> list[str]:
    code = strip_comments(text)
    if not re.search(r"qint64\s+" + STAMP_MEMBER + r"\s*=\s*0\s*;", code):
        return ["payclient.h: 缺少 qint64 m_warmPublicIpAtMs = 0 时间戳成员"]
    return []


def check_client_source(text: str) -> list[str]:
    problems: list[str] = []
    code = strip_comments(text)

    req = function_body(code, REQUEST_RE)
    if req is None:
        problems.append("payclient.cpp: 找不到 requestPublicIp() 函数体")
    else:
        if PREDICATE not in req:
            problems.append("requestPublicIp(): 未调用 publicIpCacheFresh() 判定缓存")
        # 短路分支：命中后填锁存事实并 return；不得同步 advance(IpReady)。
        hit = re.search(r"if\s*\([^)]*" + PREDICATE + r"[^\{]*\{", req)
        if not hit:
            problems.append("requestPublicIp(): 缺少缓存命中的 if 分支")
        else:
            # 从 if 处做大括号配对，取出命中分支的 { ... }。
            branch = _first_block(req[hit.start():])
            if "m_stun.fetch" in branch:
                problems.append("requestPublicIp(): 缓存命中分支仍在调用 m_stun.fetch()")
            if "m_context.publicIp" not in branch or "ipCompleted" not in branch:
                problems.append("requestPublicIp(): 缓存命中须填 publicIp 与 ipCompleted 锁存")
            if "return" not in branch:
                problems.append("requestPublicIp(): 缓存命中分支缺少 return（会落到重取）")
            if re.search(r"advance\s*\(\s*PayFlowEvent::IpReady", branch):
                problems.append("requestPublicIp(): 缓存命中不得同步 advance(IpReady)（状态机重入）")

    ready = function_body(code, IP_READY_RE)
    if ready is None:
        problems.append("payclient.cpp: 找不到 onPublicIpReady() 函数体")
    elif not re.search(r"\bm_warmPublicIpAtMs\s*=\s*QDateTime::currentMSecsSinceEpoch\s*\(\s*\)", ready):
        problems.append("onPublicIpReady(): 成功取到 IP 时未记录 m_warmPublicIpAtMs 时间戳")
    return problems


def _first_block(text: str) -> str:
    """从文本里第一个 '{' 起做大括号配对，返回 { ... } 块。"""
    start = text.find("{")
    if start < 0:
        return ""
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    return text[start:]


def findings_for(root: Path) -> list[tuple[str, str]]:
    findings: list[tuple[str, str]] = []
    flow_h = root / "include" / "core" / "payflow" / "payflow.h"
    client_h = root / "include" / "net" / "pay" / "payclient.h"
    client_cpp = root / "src" / "net" / "pay" / "payclient.cpp"
    for path, checker in (
        (flow_h, check_header),
        (client_h, check_client_header),
        (client_cpp, check_client_source),
    ):
        if not path.exists():
            findings.append((path.relative_to(root).as_posix(), "missing file"))
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for message in checker(text):
            findings.append((path.relative_to(root).as_posix(), message))
    return findings


def selftest() -> bool:
    ok = True
    good_header = (
        "constexpr qint64 " + TTL_NAME + " = 5 * 60 * 1000;\n"
        "inline bool " + PREDICATE + "(const QString &ip, qint64 fetchedAtMs, qint64 nowMs, qint64 ttlMs = " + TTL_NAME + ")\n"
        "{\n"
        "    return !ip.isEmpty() && fetchedAtMs > 0 && nowMs >= fetchedAtMs\n"
        "           && (nowMs - fetchedAtMs) < ttlMs;\n"
        "}\n"
    )
    bad_header = good_header.replace("nowMs >= fetchedAtMs", "nowMs != fetchedAtMs")
    if check_header(good_header):
        print("SELFTEST: false positive on fresh cache header")
        ok = False
    if not check_header(bad_header):
        print("SELFTEST: missed missing clock-rollback guard")
        ok = False

    good_req = (
        "void PayClient::requestPublicIp()\n{\n"
        "    if (" + PREDICATE + "(m_warmPublicIp, " + STAMP_MEMBER + ", QDateTime::currentMSecsSinceEpoch())) {\n"
        "        m_context.publicIp = m_warmPublicIp;\n"
        "        m_context.ipCompleted = true;\n"
        "        return;\n"
        "    }\n"
        "    m_stun.fetch([](const QString &) {});\n"
        "}\n"
        "void PayClient::onPublicIpReady(const QString &ip)\n{\n"
        "    m_warmPublicIp = ip;\n"
        "    " + STAMP_MEMBER + " = QDateTime::currentMSecsSinceEpoch();\n"
        "}\n"
    )
    bad_req = good_req.replace("        return;\n", "")
    if check_client_source(good_req):
        print("SELFTEST: false positive on short-circuit source")
        ok = False
    if not check_client_source(bad_req):
        print("SELFTEST: missed missing return on cache hit")
        ok = False
    reentrant = good_req.replace(
        "        m_context.ipCompleted = true;\n",
        "        m_context.ipCompleted = true;\n        advance(PayFlowEvent::IpReady);\n",
    )
    if not check_client_source(reentrant):
        print("SELFTEST: missed synchronous IpReady advance on cache hit")
        ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    findings = findings_for(root)
    if findings:
        print("公网 IP 缓存门禁不过：")
        for rel, message in findings:
            print(f"  {rel}: {message}")
        return 1
    print("OK: 公网 IP 缓存短路与有效期契约成立")
    return 0


if __name__ == "__main__":
    sys.exit(main())
