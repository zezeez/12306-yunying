#!/usr/bin/env python3
"""A3 门禁：抢票登录前置探测不得永久卡在 WaitingLogin。

三处修复必须同时在位：
1. ILoginService 发布 loginProbeRejected 事实；LoginClient::getLoginConf 在
   !canBeginConf() 时立即 emit，而不是静默丢弃；
2. LoginProbingConf/Succeeded 边补发 loginConfProbed(true)（已登录探测结论）；
3. GrabController 连接拒绝事实 + 10s 超时看门狗，回包/拒绝/超时都脱离 WaitingLogin。

Run:  python scripts/check_login_probe.py [--root DIR]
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


def func_body(text: str, header_re: str) -> str | None:
    m = re.search(header_re, text)
    if m is None:
        return None
    brace = text.find("{", m.end())
    if brace == -1:
        return None
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    contract = strip_comments((root / "include/net/contracts/iloginservice.h").read_text(encoding="utf-8"))
    client = strip_comments((root / "src/net/login/loginclient.cpp").read_text(encoding="utf-8"))
    gc = strip_comments((root / "src/app/presentation/grabcontroller.cpp").read_text(encoding="utf-8"))
    gc_h = strip_comments((root / "include/app/presentation/grabcontroller.h").read_text(encoding="utf-8"))
    fakes = strip_comments((root / "tests/app/fakes.h").read_text(encoding="utf-8"))
    stack = strip_comments((root / "src/net/networkstack.cpp").read_text(encoding="utf-8"))

    problems: list[str] = []

    # M3：登录态丢失时，订单/候补任一在跑都必须推到失败终态。
    # handleError() 内部已对两条流程各自 failIfActive()，守卫里不得再按订单状态过滤。
    lost_at = stack.find("&ILoginService::loginStateLost")
    if lost_at < 0:
        problems.append("networkstack.cpp: 缺少 loginStateLost 连接")
    else:
        lost_body = stack[lost_at:lost_at + 500]
        if "isBusy()" not in lost_body or "handleError()" not in lost_body:
            problems.append("networkstack.cpp: loginStateLost 须在 isBusy() 时调用 handleError()")
        if "orderState()" in lost_body:
            problems.append("networkstack.cpp: loginStateLost 守卫不得再按 orderState() 过滤（候补会被漏掉）")

    # 1. 接口 + getLoginConf 拒绝即回事实。
    if "void loginProbeRejected()" not in contract:
        problems.append("iloginservice.h: 缺少 loginProbeRejected() 事实信号")
    body = func_body(client, r"void LoginClient::getLoginConf\(\)")
    if body is None:
        problems.append("loginclient.cpp: 找不到 getLoginConf() 实现")
    elif not re.search(r"canBeginConf\(\)", body) or "emit loginProbeRejected()" not in body:
        problems.append("loginclient.cpp: getLoginConf() 须在 !canBeginConf() 时 emit loginProbeRejected()")

    # 2. 已登录探测结论：LoginProbingConf/Succeeded 边补发 true。
    edge = re.search(r"attach\(LoginProbingConf,\s*LoginFlowEvent::Succeeded,\s*LoginSucceeded", client)
    if edge is None:
        problems.append("loginclient.cpp: 缺少 LoginProbingConf/Succeeded 边")
    else:
        brace = client.find("{", edge.end())
        eb = func_body_from_brace(client, brace) if brace != -1 else ""
        if "emit loginConfProbed(true)" not in eb:
            problems.append("loginclient.cpp: 已登录探测须 emit loginConfProbed(true)")

    # 3. GrabController 拒绝连接 + 超时看门狗 + 两处收尾。
    if "loginProbeRejected" not in gc:
        problems.append("grabcontroller.cpp: 未连接 loginProbeRejected 事实")
    if "onLoginProbeRejected" not in gc_h or "onLoginProbeTimeout" not in gc_h:
        problems.append("grabcontroller.h: 缺少 onLoginProbeRejected / onLoginProbeTimeout 槽")
    if "m_loginProbeTimer->start()" not in gc:
        problems.append("grabcontroller.cpp: beginGrabWithLoginProbe 须启动超时看门狗")
    if "setLoginProbeTimeoutMs" not in gc_h:
        problems.append("grabcontroller.h: 缺少可注入的 setLoginProbeTimeoutMs（测试用）")
    # CPL-5：注释称"三个终局"但原来只查两个，漏了 onLoginConfProbed 的未登录分支。
    # 三个终局都要脱离 WaitingLogin（stop + loginRequired）。
    for slot in ("onLoginProbeRejected", "onLoginProbeTimeout"):
        sb = func_body(gc, rf"void GrabController::{slot}\(\)")
        if sb is None or "stop()" not in sb:
            problems.append(f"grabcontroller.cpp: {slot} 须调用 stop() 脱离 WaitingLogin")
    # 第三个终局：onLoginConfProbed 的 !isLogin 分支也必须 stop()。
    cb = func_body(gc, r"void GrabController::onLoginConfProbed\(bool isLogin\)")
    if cb is None:
        problems.append("grabcontroller.cpp: 缺少 onLoginConfProbed(bool) 定义")
    else:
        # 定位 !isLogin 分支体，确认其中调用 stop()。
        neg = re.search(r"if\s*\(\s*!\s*isLogin\s*\)\s*\{", cb)
        if neg is None:
            problems.append("grabcontroller.cpp: onLoginConfProbed 缺少 !isLogin 分支")
        else:
            depth = 0
            end = None
            for i in range(neg.end() - 1, len(cb)):
                if cb[i] == "{":
                    depth += 1
                elif cb[i] == "}":
                    depth -= 1
                    if depth == 0:
                        end = i
                        break
            branch = cb[neg.end():end] if end is not None else ""
            if "stop()" not in branch:
                problems.append("grabcontroller.cpp: onLoginConfProbed 的 !isLogin 分支须调用 stop() 脱离 WaitingLogin")

    # F29：探测失败（HTTP/空数据）必须走独立事实，不得伪装成"未登录"。
    if "void loginProbeFailed(" not in contract:
        problems.append("iloginservice.h: 缺少 loginProbeFailed(core::FeedbackMessage) 事实信号")
    reply = func_body(client, r"void LoginClient::getLoginConfReply\(QNetworkReply \*reply\)")
    if reply is None:
        problems.append("loginclient.cpp: 找不到 getLoginConfReply() 实现")
    else:
        if reply.count("emit loginProbeFailed(") < 2:
            problems.append("loginclient.cpp: HTTP 错误与空数据都须 emit loginProbeFailed()（F29）")
        if "emit loginConfProbed(false)" in reply:
            problems.append("loginclient.cpp: 探测失败路径不得伪装成 loginConfProbed(false)（F29）")
    for slot in ("onLoginProbeFailed",):
        sb = func_body(gc, rf"void GrabController::{slot}\(")
        if sb is None or "stop()" not in sb:
            problems.append(f"grabcontroller.cpp: {slot} 须脱离 WaitingLogin 并调用 stop()（F29）")
    if "emitLoginProbeFailed" not in fakes:
        problems.append("tests/app/fakes.h: 缺少 emitLoginProbeFailed() 测试辅助")

    if problems:
        print("LOGIN_PROBE VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 登录探测具备拒绝回事实 + 已登录结论 + 超时兜底")
    return 0


def func_body_from_brace(text: str, brace: int) -> str:
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    return ""


if __name__ == "__main__":
    sys.exit(main())
