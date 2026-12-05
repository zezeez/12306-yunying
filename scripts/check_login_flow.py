#!/usr/bin/env python3
"""固定 12306 登录契约与登录状态机的形状。

两条线一起守：

1. 浏览器抓到的 JS 约定（本地 loginAysnSuggestKF、UAM 明文密码、POST
   `/otn/login/userLogin`、uamflag 分流）不能被本地写法覆盖；
2. 登录流程本身必须是状态机：回包只发布事实并派事件，发请求与决定下一步
   只在 LoginFlow 已有的边动作里；界面拿状态，不驱动单步请求。

Run:  python scripts/check_login_flow.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

FILES = {
    "endpoints": "include/net/common/endpoints.h",
    "client": "src/net/login/loginclient.cpp",
    "contract": "include/net/contracts/iloginservice.h",
    "dialog": "src/app/views/dialogs/logindialog.cpp",
    "fake": "tests/app/fakes.h",
    "flow": "include/core/login/login_flow.h",
    "fsm": "include/core/login/login_fsm.h",
    "fsm_impl": "src/core/login/login_fsm.cpp",
    "test": "tests/core/loginfsm/tst_loginfsm.cpp",
}

MUST_HAVE = {
    "endpoints": [r"loginAysnSuggestKF"],
    "client": [
        r"core::loginflow::fillLocalLoginParams",
        r"core::loginflow::fillUamLoginParams",
        r"core::loginflow::fillWebLoginParams",
        r"core::loginflow::parseLocalLoginReply",
        r"eventOf\(",
        r"m_flow\.dispatch\(event, m_context\)",
        r"void LoginClient::requestWebLogin[\s\S]{0,400}HttpRequest::post\(url, param\)",
        r"QStringLiteral\(USERLOGIN\)",
    ],
    "contract": [
        r"virtual core::loginflow::LoginFlowState loginFlowState\(\) const = 0",
        r"void loginFlowStateChanged\(core::loginflow::LoginFlowState state\)",
    ],
    "fake": [r"core::loginflow::LoginFlowState loginFlowState\(\) const override"],
    "flow": [r"fillUamLoginParams", r"parseLocalLoginReply"],
    "fsm": [
        r"class LoginFlow\s*:",
        r"enum LoginFlowState",
        r"enum class LoginFlowEvent",
        r"LoginFlowEvent eventOf\(LoginVerdict verdict\)",
    ],
}

MUST_NOT_HAVE = {
    "client": [
        r"sm4_encrypt_ecb",
        r"loginIndex",
        r"HttpRequest::get\s*\([^;]{0,120}USERLOGIN",
    ],
    "contract": [r"\buserLogin\s*\(", r"\bpassportUamtk\s*\(", r"loginIndex"],
    "dialog": [r"login->userLogin\s*\(", r"login->passportUamtk\s*\("],
    "fake": [r"\buserLogin\s*\(\)\s*override", r"\bpassportUamtk\s*\(\)\s*override", r"loginIndex"],
    "fsm": [r"Q_ASSERT"],
}

# 回包里不允许再出现的下一步动作。它们在状态机边动作上调用。
STEP_REQUESTS = (
    "requestLoginConf", "requestUamtkStatic", "requestPasswordStep",
    "requestUamPassword", "requestSmsLogin", "requestSmsCode",
    "requestWebLogin", "requestUamtk", "requestUamAuthClient",
    "requestCreateQrCode", "requestCheckQrCode", "requestLogout",
    "initMy12306Api", "finishLogin",
)

# 后台自检（conf / uamtk-static）可以被用户显式扫码抢占；抢占后迟到回包按状态隔离。
PREEMPTION = {
    "client": [
        "attach(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr, beginQr)",
        "attach(LoginCheckingUam, LoginFlowEvent::BeginQr, LoginFetchingQr, beginQr)",
        "m_flow.state() == LoginProbingConf",
        "m_flow.state() == LoginCheckingUam",
    ],
    "fsm_impl": [
        "addTransition(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr)",
        "addTransition(LoginCheckingUam, LoginFlowEvent::BeginQr, LoginFetchingQr)",
    ],
    "test": ["beginQrPreemptsBackgroundChecks"],
}

REPLY_RE = re.compile(r"void\s+LoginClient::(\w+Reply)\s*\(QNetworkReply\s*\*reply\)\s*\{")
ADVANCE_RE = re.compile(r"void\s+LoginClient::advance\s*\(LoginFlowEvent\s+event\)\s*\{")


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


def shape_findings(text: str) -> list[str]:
    findings: list[str] = []

    for match in REPLY_RE.finditer(text):
        name = match.group(1)
        body = function_body(text, match.end() - 1)
        for step in STEP_REQUESTS:
            if re.search(rf"\b{step}\s*\(", body):
                findings.append(f"{name}() calls {step}() directly; dispatch an event")
        if "http().send(" in body:
            findings.append(f"{name}() sends a request; only machine actions may do that")
        # initLoginCookieReply 只是确认响应可达，不涉及流程推进。
        publishes = re.search(r"\badvance\s*\(|\bemit\s+\w+\s*\(", body) is not None
        delegates = name == "smsLoginReply" and re.search(
            r"\b(?:localLoginReply|uamPasswordReply)\s*\(", body) is not None
        if name != "initLoginCookieReply" and not (publishes or delegates):
            findings.append(f"{name}() neither publishes a fact nor advances the login flow")

    advance = ADVANCE_RE.search(text)
    if advance is None:
        findings.append("LoginClient::advance() is missing")
    else:
        body = function_body(text, advance.end() - 1)
        if len(re.findall(r"m_flow\.dispatch\s*\(", body)) != 1:
            findings.append("m_flow.dispatch() must be called only inside advance()")
        if len(re.findall(r"m_flow\.dispatch\s*\(", text)) != 1:
            findings.append("m_flow.dispatch() found outside LoginClient::advance()")
    return findings


def check_texts(texts: dict[str, str]) -> list[str]:
    findings: list[str] = []
    for key, patterns in MUST_HAVE.items():
        text = texts.get(key, "")
        for pattern in patterns:
            if re.search(pattern, text, re.DOTALL) is None:
                findings.append(f"{FILES[key]}: missing required pattern {pattern}")
    for key, patterns in MUST_NOT_HAVE.items():
        text = texts.get(key, "")
        for pattern in patterns:
            if re.search(pattern, text, re.DOTALL) is not None:
                findings.append(f"{FILES[key]}: forbidden pattern {pattern}")
    for key, fragments in PREEMPTION.items():
        text = texts.get(key, "")
        for fragment in fragments:
            if fragment not in text:
                findings.append(f"{FILES[key]}: missing preemption guard {fragment}")
    findings.extend(f"src/net/login/loginclient.cpp: {reason}"
                    for reason in shape_findings(texts.get("client", "")))
    return findings


def selftest() -> bool:
    good = {
        "endpoints": "#define LOGINAYSNSUGGEST BASEURL PUBLICNAME \"/login/loginAysnSuggestKF\"",
        "client": """
            core::loginflow::fillLocalLoginParams(params, user, pass);
            core::loginflow::fillUamLoginParams(params, user, pass);
            core::loginflow::fillWebLoginParams(params);
            core::loginflow::parseLocalLoginReply(reply);
            void LoginClient::requestWebLogin() {
                QUrl url(QStringLiteral(USERLOGIN));
                http().send(HttpRequest::post(url, param),
                            [this](QNetworkReply *r) { webLoginReply(r); });
            }
            void LoginClient::advance(LoginFlowEvent event) {
                const auto result = m_flow.dispatch(event, m_context);
                (void)eventOf(LoginVerdict::Proceed);
            }
            void LoginClient::localLoginReply(QNetworkReply *reply) {
                advance(LoginFlowEvent::Succeeded);
            }
            void LoginClient::setupFlow() {
                attach(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr, beginQr);
                attach(LoginCheckingUam, LoginFlowEvent::BeginQr, LoginFetchingQr, beginQr);
            }
            void LoginClient::getLoginConfReply(QNetworkReply *reply) {
                if (m_flow.state() == LoginProbingConf) advance(LoginFlowEvent::Succeeded);
            }
            void LoginClient::uamtkStaticReply(QNetworkReply *reply) {
                if (m_flow.state() == LoginCheckingUam) advance(LoginFlowEvent::Succeeded);
            }
        """,
        "fsm_impl": """
            addTransition(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr);
            addTransition(LoginCheckingUam, LoginFlowEvent::BeginQr, LoginFetchingQr);
        """,
        "test": "void LoginFlowTest::beginQrPreemptsBackgroundChecks() {}",
        "contract": ("virtual core::loginflow::LoginFlowState loginFlowState() const = 0; "
                     "void loginFlowStateChanged(core::loginflow::LoginFlowState state);"),
        "dialog": "qrCodeRefreshTimer->stop();",
        "fake": "core::loginflow::LoginFlowState loginFlowState() const override { return LoginIdle; }",
        "flow": "void fillUamLoginParams(...); LocalLoginReply parseLocalLoginReply(...);",
        "fsm": ("class LoginFlow : public FlowMachine {...}; enum LoginFlowState {...}; "
                "enum class LoginFlowEvent {...}; "
                "LoginFlowEvent eventOf(LoginVerdict verdict) { return LoginFlowEvent::None; }"),
    }
    if check_texts(good):
        print(f"SELFTEST: false positive on clean sources: {check_texts(good)}")
        return False

    bad = dict(good)
    bad["endpoints"] = "loginAysnSuggest"
    if not check_texts(bad):
        print("SELFTEST: missed stale local-login endpoint")
        return False

    bad = dict(good)
    bad["client"] += "\nsm4_encrypt_ecb(passwd, key);\n"
    if not check_texts(bad):
        print("SELFTEST: missed SM4 wrapper leaking back into LoginClient")
        return False

    bad = dict(good)
    bad["contract"] += "\nvirtual void userLogin() = 0;\n"
    if not check_texts(bad):
        print("SELFTEST: missed single-step userLogin() on the contract")
        return False

    bad = dict(good)
    bad["client"] = bad["client"].replace(
        "void LoginClient::localLoginReply(QNetworkReply *reply) {\n"
        "                advance(LoginFlowEvent::Succeeded);\n            }",
        "void LoginClient::localLoginReply(QNetworkReply *reply) {\n"
        "                requestWebLogin();\n            }")
    if not check_texts(bad):
        print("SELFTEST: missed a reply that directly calls the next step")
        return False

    bad = dict(good)
    bad["client"] = bad["client"].replace(
        "const auto result = m_flow.dispatch(event, m_context);",
        "const auto result = m_flow.dispatch(event, m_context);\n"
        "                m_flow.dispatch(LoginFlowEvent::Failed, m_context);")
    if not check_texts(bad):
        print("SELFTEST: missed dispatch outside advance()")
        return False

    bad = dict(good)
    bad["fsm_impl"] = good["fsm_impl"].replace(
        "addTransition(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr);", "")
    if not check_texts(bad):
        print("SELFTEST: missed QR preemption edge on conf probe")
        return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    texts: dict[str, str] = {}
    missing: list[str] = []
    for key, rel in FILES.items():
        path = root / rel
        if not path.is_file():
            missing.append(rel)
            continue
        texts[key] = path.read_text(encoding="utf-8", errors="replace")
    if missing:
        for rel in missing:
            print(f"MISSING: {rel}")
        return 1

    violations = check_texts(texts)
    if violations:
        print(f"LOGIN FLOW VIOLATIONS ({len(violations)})\n")
        for reason in violations:
            print(f"  {reason}")
        return 1
    print("OK: 登录回包只派事件，12306 JS 契约与登录状态机形状均保持")
    return 0


if __name__ == "__main__":
    sys.exit(main())
