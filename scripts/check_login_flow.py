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
    "client_h": "include/net/login/loginclient.h",
    "contract": "include/net/contracts/iloginservice.h",
    "client_h": "include/net/login/loginclient.h",
    "order_replies": "src/net/orderflow/orderflowcontroller_replies.cpp",
    "candidate_replies": "src/net/orderflow/candidateflowcontroller_replies.cpp",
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
        # F02：轮次代次校验——beginRound/logout 递增，轮次内回包按代次丢弃迟到包。
        r"m_round\.invalidate\(\)",
        r"const quint64 serial = m_round\.value\(\)",
        r"if \(isStaleRound\(serial\)\) \{ return; \}",
    ],
    "client_h": [
        r"core::flow::RoundToken m_round",
        r"bool isStaleRound\(quint64 serial\) const",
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
ADVANCE_RE = re.compile(r"(?:void|bool)\s+LoginClient::advance\s*\(LoginFlowEvent\s+event\)\s*\{")
PUBLISH_RE = re.compile(r"void\s+LoginClient::reportSessionLost\s*\(\s*\)\s*\{")
FINISH_RE = re.compile(r"void\s+LoginClient::finishLogin\s*\([^)]*\)\s*\{")
SESSION_LOST_EDGE_RE = re.compile(
    r"attach\(LoginCheckingUam,\s*LoginFlowEvent::SessionLost")
KEEPALIVE_REPLY_RE = re.compile(
    r"void\s+LoginClient::initMy12306ApiReply\s*\(QNetworkReply\s*\*reply\)\s*\{")
QR_CHECK_REPLY_RE = re.compile(
    r"void\s+LoginClient::qrCheckReply\s*\(QNetworkReply\s*\*reply\)\s*\{")
ORDER_REPLY_KEY = "order_replies"
CANDIDATE_REPLY_KEY = "candidate_replies"


def reprobe_findings(texts: dict[str, str]) -> list[str]:
    """守住 loginStateLost 事实的来源与 conf 重探契约。

    登录失效通知只允许两类真实源：
      * 保活定时器 initMy12306ApiReply 发现 /otn/login/init；
      * 下单/候补的失效回包（orderflow/candidateflow 的 *_replies.cpp）。
    它们统一调 ILoginService::reportSessionLost()，由 LoginClient 发布事实，
    再排队重探 conf。两个触发源都以登录态为前提（保活定时器只在 finishLogin
    启动；下单/候补只有登录后才可能执行），因此无需"是否曾登录过"门闩。

    自检路径 conf → NeedUam → uamtk-static → SessionLost 只是"未登录"稳定结论，
    不属失效：既不发通知也不重探，否则每轮 2 请求无退避自激。
    """
    findings: list[str] = []
    text = texts.get("client", "")
    header = texts.get("client_h", "")
    contract = texts.get("contract", "")
    if not re.search(r"virtual\s+void\s+reportSessionLost\s*\(\s*\)\s*=\s*0", contract):
        findings.append("iloginservice.h: missing reportSessionLost() pure virtual on contract")
    if not re.search(r"void\s+reportSessionLost\s*\(\s*\)\s*override", header):
        findings.append("loginclient.h: missing reportSessionLost() override")

    publish = PUBLISH_RE.search(text)
    if publish is None:
        findings.append("LoginClient::reportSessionLost() is missing")
    else:
        body = function_body(text, publish.end() - 1)
        if "http().clearAnonymousSession()" not in body:
            findings.append("reportSessionLost(): must clear anonymous JSESSIONID snapshot")
        if "emit loginStateLost()" not in body:
            findings.append("reportSessionLost(): must publish loginStateLost fact")
        # 重探必须保留、必须排队且受 canBeginConf() 守卫；门闩已由"触发源即
        # 登录态"这一前提取代，不得再引入额外状态。
        if "QMetaObject::invokeMethod" not in body:
            findings.append("reportSessionLost(): conf reprobe must be queued")
        if "canBeginConf()" not in body or "BeginConf" not in body:
            findings.append("reportSessionLost(): queued reprobe must be guarded by canBeginConf()")
        if "m_hasLoggedIn" in body:
            findings.append("reportSessionLost(): redundant m_hasLoggedIn latch must be removed")
    # emit 只能走统一出口，任何绕过出口的裸 emit 都可能重新引入自激环。
    emits = len(re.findall(r"emit\s+loginStateLost\s*\(\s*\)", text))
    if emits != 1:
        findings.append(f"emit loginStateLost() must appear exactly once (found {emits})")

    edge = SESSION_LOST_EDGE_RE.search(text)
    if edge is None:
        findings.append("LoginCheckingUam/SessionLost edge is missing")
    else:
        brace = text.find("{", edge.end())
        body = function_body(text, brace) if brace != -1 else ""
        code_only = re.sub(r"//[^\n]*|/\*[\s\S]*?\*/", "", body)
        for forbidden in ("reportSessionLost(", "emit loginStateLost", "getLoginConf("):
            if forbidden in code_only:
                findings.append(
                    f"SessionLost self-check must NOT call {forbidden} — "
                    "not-logged-in is a stable state, not a session failure"
                )
    keepalive = KEEPALIVE_REPLY_RE.search(text)
    if keepalive is None:
        findings.append("initMy12306ApiReply() is missing")
    elif "reportSessionLost()" not in function_body(text, keepalive.end() - 1):
        findings.append("initMy12306ApiReply() must call reportSessionLost() for real expiry")

    # 下单/候补失效回包必须报告失效；不得再用只重探不通知的 getLoginConf()。
    for key, label in ((ORDER_REPLY_KEY, "order"), (CANDIDATE_REPLY_KEY, "candidate")):
        source = texts.get(key, "")
        if "m_login.reportSessionLost()" not in source:
            findings.append(f"FILES[{key}]: {label} expiry reply must call m_login.reportSessionLost()")

    # 保活定时器是自动失效探测的唯一入口，必须只在登录成功时启动——
    # 这正是 reportSessionLost() 无需门闩的前提，门禁要锁住它。
    finish = FINISH_RE.search(text)
    if finish is None:
        findings.append("LoginClient::finishLogin() is missing")
    else:
        finish_body = function_body(text, finish.end() - 1)
        if "m_keepLoginTimer.start()" not in finish_body:
            findings.append("finishLogin() must start the keep-alive timer")
        if "m_hasLoggedIn" in finish_body:
            findings.append("finishLogin(): redundant m_hasLoggedIn latch must be removed")
    return findings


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
        publishes = re.search(
            r"\badvance\s*\(|\bemit\s+\w+\s*\(|\breportSessionLost\s*\(", body
        ) is not None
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


def sms_timing_findings(texts: dict[str, str]) -> list[str]:
    """B4：短信倒计时只能由"命令已被状态机接受"的事实启动。"""
    findings: list[str] = []
    contract = texts.get("contract", "")
    if "void smsRequestAccepted()" not in contract:
        findings.append("iloginservice.h: missing smsRequestAccepted() fact")

    client = texts.get("client", "")
    send = re.search(r"void\s+LoginClient::sendSmsRequest\s*\([^)]*\)\s*\{", client)
    if send is None:
        findings.append("LoginClient::sendSmsRequest() is missing")
    else:
        body = function_body(client, send.end() - 1)
        if "SmsRequested" not in body:
            findings.append("sendSmsRequest() must dispatch SmsRequested")
        if "emit smsRequestAccepted()" not in body:
            findings.append("sendSmsRequest() must publish accepted fact")

    dialog = texts.get("dialog", "")
    refresh = re.search(r"void\s+LoginDialog::smsRefreshLimit\s*\(\s*\)\s*\{", dialog)
    if refresh is None:
        findings.append("LoginDialog::smsRefreshLimit() is missing")
    elif "smsCountdownTimer->start()" in function_body(dialog, refresh.end() - 1):
        findings.append("smsRefreshLimit() must NOT start countdown before acceptance")

    start = re.search(r"void\s+LoginDialog::startSmsCountdown\s*\(\s*\)\s*\{", dialog)
    if start is None or "smsCountdownTimer->start()" not in function_body(dialog, start.end() - 1):
        findings.append("LoginDialog::startSmsCountdown() must own the countdown start")
    if "&ILoginService::smsRequestAccepted" not in dialog:
        findings.append("LoginDialog must wire smsRequestAccepted to startSmsCountdown()")
    return findings


def qr_status_findings(texts: dict[str, str]) -> list[str]:
    """checkqr 的 status=1 是瞬态事实，不能因 Content-Type 误判被吞掉。

    replyIsOk()/parseJson() 会先按 Content-Type 判定正文是否为 JSON。12306 的
    checkqr 偶发返回非 JSON Content-Type（但正文仍是合法 JSON），旧写法会把整包
    判成 NotJson，导致界面收不到"已扫码"，二维码随后自然过期。这里要求传输层
    只用 checkReplyOk()，正文一律按 JSON 宽容解析。
    """
    client = texts.get("client", "")
    match = QR_CHECK_REPLY_RE.search(client)
    if match is None:
        return ["LoginClient::qrCheckReply() is missing"]
    body = function_body(client, match.end() - 1)
    findings: list[str] = []
    if "http().checkReplyOk(reply)" not in body:
        findings.append("qrCheckReply(): transport check must use checkReplyOk()")
    if re.search(r"\breplyIsOk\s*\(|\bparseJson\s*\(", body):
        findings.append("qrCheckReply(): must not gate status on Content-Type JSON parsing")
    if "QJsonDocument::fromJson" not in body:
        findings.append("qrCheckReply(): body must be parsed as JSON independent of Content-Type")
    if "result_code" not in body:
        findings.append("qrCheckReply(): must read result_code")
    if "emit qrCodeStatusChanged" not in body:
        findings.append("qrCheckReply(): must publish qrCodeStatusChanged")
    if "judgeQrCheckReply(" not in body:
        findings.append("qrCheckReply(): must dispatch verdict via judgeQrCheckReply()")
    return findings


SUCCESS_GUARD_RE = re.compile(r"if\s*\(\s*verdict\s*!=\s*LoginVerdict::Proceed\s*\)")
# 这两个回包里会被界面弹成 QMessageBox 的 loginMessage 发布点。
SUCCESS_POPUP_EMITS = {
    "localLoginReply": (
        "emit loginMessage(outcome.otherMessage)",
        "emit loginMessage(outcome.notice)",
    ),
    "uamPasswordReply": ("emit loginMessage(message)",),
}


def success_popup_findings(texts: dict[str, str]) -> list[str]:
    """登录成功不得弹窗：成功事实走 loginSucceeded / 状态栏，不占 loginMessage。

    localLoginReply / uamPasswordReply 仍可用 loginMessage 发布失败与 UAM 提示，
    但这些发布点必须在 ``verdict != LoginVerdict::Proceed`` 守卫内，否则服务端
    成功回包里的文案（如 otherMsg）会被界面弹成模态框挡住主界面。
    """
    findings: list[str] = []
    client = texts.get("client", "")
    for name, fragments in SUCCESS_POPUP_EMITS.items():
        match = re.search(
            rf"void\s+LoginClient::{name}\s*\([^)]*\)\s*\{{", client)
        if match is None:
            continue  # shape_findings() 已负责报告缺失的回包
        body = function_body(client, match.end() - 1)
        present = [frag for frag in fragments if frag in body]
        if not present:
            continue
        guard = SUCCESS_GUARD_RE.search(body)
        if guard is None:
            findings.append(
                f"{name}(): loginMessage popup publishes must be guarded by "
                "verdict != LoginVerdict::Proceed")
            continue
        guard_body = function_body(body, guard.end() - 1)
        for frag in present:
            if frag not in guard_body:
                findings.append(
                    f"{name}(): '{frag}' must be inside the non-success guard")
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
    findings.extend(f"src/net/login/loginclient.cpp: {reason}"
                    for reason in success_popup_findings(texts))
    findings.extend(reprobe_findings(texts))
    findings.extend(sms_timing_findings(texts))
    findings.extend(qr_status_findings(texts))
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
                attach(LoginCheckingUam, LoginFlowEvent::SessionLost, LoginIdle, [this](LoginContext &) {
                    m_keepLoginTimer.stop();
                });
            }
            void LoginClient::getLoginConfReply(QNetworkReply *reply) {
                if (m_flow.state() == LoginProbingConf) advance(LoginFlowEvent::Succeeded);
            }
            void LoginClient::uamtkStaticReply(QNetworkReply *reply) {
                if (m_flow.state() == LoginCheckingUam) advance(LoginFlowEvent::Succeeded);
            }
            void LoginClient::reportSessionLost() {
                http().clearAnonymousSession();
                emit loginStateLost();
                QMetaObject::invokeMethod(this, [this]() {
                    if (m_flow.canBeginConf()) advance(LoginFlowEvent::BeginConf);
                }, Qt::QueuedConnection);
            }
            void LoginClient::initMy12306ApiReply(QNetworkReply *reply) {
                reportSessionLost();
            }
            void LoginClient::finishLogin() {
                emit loginSucceeded();
                if (!m_keepLoginTimer.isActive()) { m_keepLoginTimer.start(); }
            }
            void LoginClient::sendSmsRequest(const QString &tail) {
                m_context.smsIdCardTail = tail;
                if (advance(LoginFlowEvent::SmsRequested)) emit smsRequestAccepted();
            }
            void LoginClient::qrCheckReply(QNetworkReply *reply) {
                const core::ReplyResult replyCheck = http().checkReplyOk(reply);
                int qrStatus = 0;
                bool parsed = false;
                if (replyCheck.isOk()) {
                    QJsonParseError parseError;
                    const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &parseError);
                    if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
                        const QJsonObject top = doc.object();
                        if (top.contains(_("result_code"))) {
                            qrStatus = top.value(_("result_code")).toVariant().toInt();
                            parsed = true;
                        }
                    }
                }
                const bool replyOk = replyCheck.isOk() && parsed;
                if (replyOk) emit qrCodeStatusChanged(qrStatus);
                advance(eventOf(judgeQrCheckReply(replyOk, qrStatus)));
            }
            void LoginClient::beginRound(LoginContext &context) {
                m_round.invalidate();
                cancelQrPoll(context);
                context.clear();
                context.config = configSnapshot();
            }
            void LoginClient::requestUamtk() {
                const quint64 serial = m_round.value();
                http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *r) {
                    if (isStaleRound(serial)) { return; }
                    uamtkReply(r);
                });
            }
        """,
        "client_h": ("void reportSessionLost() override; "
                     "core::flow::RoundToken m_round; "
                     "bool isStaleRound(quint64 serial) const { return m_round.isStale(serial); }"),
        "order_replies": "m_login.reportSessionLost();",
        "candidate_replies": "m_login.reportSessionLost();",
        "fsm_impl": """
            addTransition(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr);
            addTransition(LoginCheckingUam, LoginFlowEvent::BeginQr, LoginFetchingQr);
        """,
        "test": "void LoginFlowTest::beginQrPreemptsBackgroundChecks() {}",
        "contract": ("virtual core::loginflow::LoginFlowState loginFlowState() const = 0; "
                     "void loginFlowStateChanged(core::loginflow::LoginFlowState state); "
                     "virtual void reportSessionLost() = 0; "
                     "void smsRequestAccepted();"),
        "dialog": ("qrCodeRefreshTimer->stop(); "
                   "connect(client, &ILoginService::smsRequestAccepted, this, "
                   "&LoginDialog::startSmsCountdown, Qt::QueuedConnection); "
                   "void LoginDialog::smsRefreshLimit() { "
                   "m_executor->post([login = m_login, smsIdCard]() { "
                   "login->sendSmsRequest(smsIdCard); }); } "
                   "void LoginDialog::startSmsCountdown() { "
                   "smsCountdownTimer->start(); }"),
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

    bad = dict(good)
    bad["client"] = good["client"].replace(
        "QMetaObject::invokeMethod(this, [this]() {\n"
        "                    if (m_flow.canBeginConf()) advance(LoginFlowEvent::BeginConf);\n"
        "                }, Qt::QueuedConnection);", "")
    if not check_texts(bad):
        print("SELFTEST: missed missing queued conf reprobe in reportSessionLost")
        return False

    bad = dict(good)
    bad["client"] = good["client"].replace(
        "attach(LoginCheckingUam, LoginFlowEvent::SessionLost, LoginIdle, [this](LoginContext &) {\n"
        "                    m_keepLoginTimer.stop();\n                });",
        "attach(LoginCheckingUam, LoginFlowEvent::SessionLost, LoginIdle, [this](LoginContext &) {\n"
        "                    reportSessionLost();\n                });")
    if not check_texts(bad):
        print("SELFTEST: missed SessionLost self-check notifying session failure")
        return False

    bad = dict(good)
    bad["order_replies"] = "m_login.getLoginConf();"
    if not check_texts(bad):
        print("SELFTEST: missed order reply using getLoginConf instead of reportSessionLost")
        return False

    bad = dict(good)
    bad["client"] = good["client"].replace("m_keepLoginTimer.start();", "")
    if not check_texts(bad):
        print("SELFTEST: missed finishLogin not starting keep-alive timer")
        return False

    bad = dict(good)
    bad["dialog"] = good["dialog"].replace(
        "void LoginDialog::smsRefreshLimit() { "
        "m_executor->post([login = m_login, smsIdCard]() { "
        "login->sendSmsRequest(smsIdCard); }); } ",
        "void LoginDialog::smsRefreshLimit() { smsCountdownTimer->start(); } ")
    if not check_texts(bad):
        print("SELFTEST: missed countdown started before SMS acceptance")
        return False

    bad = dict(good)
    bad["client"] = good["client"].replace(
        "http().checkReplyOk(reply)", "http().replyIsOk(reply, response)")
    if not qr_status_findings(bad):
        print("SELFTEST: missed checkqr gated by Content-Type JSON parsing")
        return False

    bad = dict(good)
    bad["client"] = good["client"].replace(
        "QJsonDocument::fromJson(reply->readAll(), &parseError)", "")
    if not qr_status_findings(bad):
        print("SELFTEST: missed checkqr body not parsed as JSON")
        return False

    # 登录成功不得弹窗：成功路径无守卫地发 loginMessage 必须报红。
    bad = dict(good)
    bad["client"] = good["client"].replace(
        "void LoginClient::localLoginReply(QNetworkReply *reply) {\n"
        "                advance(LoginFlowEvent::Succeeded);\n"
        "            }",
        "void LoginClient::localLoginReply(QNetworkReply *reply) {\n"
        "                emit loginMessage(outcome.otherMessage);\n"
        "                advance(LoginFlowEvent::Succeeded);\n"
        "            }")
    if not success_popup_findings(bad):
        print("SELFTEST: missed unguarded success popup in localLoginReply")
        return False

    bad = dict(good)
    bad["client"] = ("void LoginClient::uamPasswordReply(QNetworkReply *reply) {\n"
                     "    emit loginMessage(message);\n"
                     "    advance(LoginFlowEvent::Succeeded);\n"
                     "}")
    if not success_popup_findings(bad):
        print("SELFTEST: missed unguarded success popup in uamPasswordReply")
        return False

    guarded = {
        "client": ("void LoginClient::localLoginReply(QNetworkReply *reply) {\n"
                   "    if (verdict != LoginVerdict::Proceed) {\n"
                   "        emit loginMessage(outcome.otherMessage);\n"
                   "        emit loginMessage(outcome.notice);\n"
                   "    }\n"
                   "    advance(LoginFlowEvent::Succeeded);\n"
                   "}")
    }
    if success_popup_findings(guarded):
        print("SELFTEST: false positive on guarded failure popup")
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
