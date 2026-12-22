#!/usr/bin/env python3
"""登录探测门禁：协议事实完整 + 抢票前不再重复探测登录态。

两类检查：
1. 登录探测协议仍须完整（启动探测、二维码登录等仍依赖它）：
   - ILoginService 发布 loginProbeRejected；LoginClient::getLoginConf 在
     !canBeginConf() 时立即 emit，而不是静默丢弃；
   - LoginProbingConf/Succeeded 边补发 loginConfProbed(true)；
   - 探测失败（HTTP/空数据）走 loginProbeFailed，不伪装成未登录。
2. 抢票/下单/候补启动前不再单独探测登录态：5 分钟保活维护登录态，失效时
   由下单/候补流程第一步（requestCheckUser / chechFace）要求重新登录。
   GrabController 不得再持有 ILoginService、WaitingLogin 状态、探测看门狗或
   loginRequired 信号；getLoginConf 只应由启动时调用。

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

    # 3. 抢票/下单/候补启动前不得再探测登录态（反向锁定）。
    #    5 分钟保活 + 流程首步 checkUser/chechFace 已覆盖登录失效，重复探测
    #    只会引入 WaitingLogin 卡死面，因此这些符号必须从 GrabController 消失。
    forbidden_probe = (
        "WaitingLogin", "getLoginConf", "m_loginProbeTimer", "loginRequired",
        "setLoginProbeTimeoutMs", "ILoginService", "onLoginConfProbed",
        "onLoginProbeRejected", "onLoginProbeFailed", "onLoginProbeTimeout",
        "beginGrabWithLoginProbe",
    )
    for token in forbidden_probe:
        if token in gc or token in gc_h:
            problems.append(f"grabcontroller: 不应残留前置登录探测符号 {token}")
    main_c = strip_comments((root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8"))
    if "GrabController::loginRequired" in main_c:
        problems.append("mainwindow.cpp: 不应再连接 GrabController::loginRequired")
    app_main = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))
    if "login()->getLoginConf()" not in app_main:
        problems.append("appruntime.cpp: 启动探测须保留（5 分钟保活的初值来源）")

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
    if "emitLoginProbeFailed" not in fakes:
        problems.append("tests/app/fakes.h: 缺少 emitLoginProbeFailed() 测试辅助")

    if problems:
        print("LOGIN_PROBE VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 登录探测协议完整，且抢票前不再重复探测登录态")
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
