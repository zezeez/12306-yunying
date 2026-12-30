#!/usr/bin/env python3
"""守住余票查询的 Cookie 三态契约，防止 12306 风控误报回潮。

2026-12-05 的现象：点查询返回
  https://www.12306.cn/mormhweb/logFiles/error.html: 12306响应异常，可能此设备已暂时被限制访问
根因不是设备被限流，而是余票查询丢了 JSESSIONID：12306 的 queryE→queryG 链要求
带这个容器会话 Cookie，缺了就 302 到 error.html（正文"网络可能存在问题，请您重试一下"），
被 parseJson 归类成限流。实测：只带 JSESSIONID 查询即 200 + JSON。

单一 QNAM 下的三态契约（不再恢复 nam2）：

  * CookieScope::Full    带 CookieJar 里全部 Cookie（普通请求、默认查询）；
  * CookieScope::Session 只带 JSESSIONID，且必须是匿名阶段捕获的那个值，
                         不是登录后被 12306 换发、留在 Jar 里的登录态值；
  * CookieScope::None    一条 Cookie 都不带（公网 IP、升级包、支付网关探测）。

不变量：

  * query() 工厂只能产出 Full/Session（配置映射 queryCookieScope），绝不能是 None；
  * queryCookieScope(true) → Session，false → Full；
  * anonymousGet/anonymousPost 必须保持 None；
  * NetworkAdapter 对 Session/None 双向封死 Cookie：Load=Manual 关掉 QNAM 自动
    补 Cookie，Save=Manual 阻止回包 Set-Cookie 写回共享 Jar（否则匿名换发的
    JSESSIONID 会覆盖登录态值，下单就带上错误会话）；Session 手动拼 CookieAPI
    的匿名 JSESSIONID 快照（独立于 Jar、不落盘），Full 用 Jar 里的值；
  * Session 回包换发的 JSESSIONID 只刷新内存快照、不进 Jar——等价于旧版 nam2
    独立 Jar 的隔离，是"不用双 nam"最关键的一处闭环；
  * CookieAPI 在匿名阶段（initLoginCookieReply）捕获，Jar 已有 tk/uamtk 时拒绝，
    登录态失效（loginStateLost）时清空；
  * R1-B5.3：匿名快照为空时 Session 失败关闭，不回退 Jar 里的登录 JSESSIONID；
    组合根按 anonymous_query 配置显式建立快照（single-flight 引导请求，零 Cookie
    访问 LEFTTICKETINIT），设置从关切到开再触发一次；
  * 三个查询调用点（主查询/沿途站/候补跨日期）都按用户配置传 scope；
  * 设置项 kQueryTicketAnonymousQuery 贯穿 config_keys/schema/bindings/UI；
  * 测试用真实 QNAM 卡住"Full/Session 的 JSESSIONID 是两个不同的值"；
    限流诊断日志不能被一并删掉。

用法：
    python scripts/check_query_cookie.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

FILES = {
    "request": "include/net/transport/http_request.h",
    "adapter": "src/net/transport/networkadapter.cpp",
    "adapter_h": "include/net/transport/networkadapter.h",
    "cookieapi_h": "include/net/transport/cookieapi.h",
    "cookieapi": "src/net/transport/cookieapi.cpp",
    "httptransport_h": "include/net/transport/httptransport.h",
    "loginclient": "src/net/login/loginclient.cpp",
    "transport": "src/net/transport/httptransport.cpp",
    "main": "src/app/shell/appruntime.cpp",
    "net_test": "tests/net/net/tst_net.cpp",
    "classifier": "src/net/transport/reply_classifier.cpp",
    "config_keys": "include/core/config/config_keys.h",
    "schema": "src/core/config/config_schema.cpp",
    "bindings": "src/core/config/config_bindings.cpp",
    "user_config": "include/core/domain/user_config.h",
    "settings_ui": "src/app/views/dialogs/settings/generalsettingspage.cpp",
    "queryticket": "src/net/query/queryticket.cpp",
    "midstation": "src/net/query/midstation.cpp",
    "candidate": "src/net/orderflow/candidateflowcontroller_requests.cpp",
}

QUERY_BODY_RE = re.compile(
    r"static\s+HttpRequest\s+query\s*\([^)]*\)\s*\{(?P<body>.*?)\}",
    re.S,
)
HELPER_RE = re.compile(
    r"inline\s+CookieScope\s+queryCookieScope\s*\([^)]*\)\s*\{(?P<body>.*?)\}",
    re.S,
)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def body_of(pattern: re.Pattern[str], text: str) -> str | None:
    match = pattern.search(text)
    return match.group("body") if match else None


def balanced_body_after(text: str, marker: re.Pattern[str]) -> str | None:
    """取标记之后第一个 {...} 的完整函数体（大括号配对，不做字符串词法）。"""
    match = marker.search(text)
    if match is None:
        return None
    # 从标记起点开始找：标记自身可能已把紧随其后的 "{" 包含进匹配。
    start = text.find("{", match.start())
    if start < 0:
        return None
    depth = 0
    for index in range(start, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return text[start + 1:index]
    return None


def check_texts(texts: dict[str, str]) -> list[str]:
    violations: list[str] = []

    request = strip_comments(texts.get("request", ""))
    if not re.search(r"enum\s+class\s+CookieScope\s*\{[^}]*\bFull\b[^}]*\bSession\b[^}]*\bNone\b",
                     request, re.S):
        violations.append("http_request.h: CookieScope 缺少 Full/Session/None 三态")

    body = body_of(QUERY_BODY_RE, request)
    if body is None:
        violations.append("http_request.h: 找不到 HttpRequest::query() 工厂")
    else:
        if "CookieScope::None" in body:
            violations.append(
                "HttpRequest::query(): 不得产出 CookieScope::None——会丢掉 JSESSIONID，"
                "查询被 302 到 error.html 并误报设备限流"
            )
        if not re.search(r"\br\.cookies\s*=\s*scope\b", body):
            violations.append("HttpRequest::query(): 必须按调用方传入的 scope 设置 cookies")
        if not re.search(r"\br\.url\s*=\s*url\b", body):
            violations.append("HttpRequest::query(): 缺少 url 赋值")

    helper = body_of(HELPER_RE, request)
    if helper is None:
        violations.append("http_request.h: 缺少 queryCookieScope() 配置映射")
    else:
        if not re.search(r"\?\s*CookieScope::Session\s*:\s*CookieScope::Full", helper):
            violations.append("queryCookieScope(): 必须映射 true→Session、false→Full")
        if "CookieScope::None" in helper:
            violations.append("queryCookieScope(): 不得映射出 None")

    # 真正的匿名工厂不能被一起改成非匿名：它们用于公网 IP/升级包/支付网关。
    for name in ("anonymousGet", "anonymousPost"):
        factory = body_of(re.compile(
            rf"static\s+HttpRequest\s+{name}\s*\([^)]*\)\s*\{{(?P<body>.*?)\}}", re.S
        ), request)
        if factory is None:
            violations.append(f"http_request.h: 找不到 {name}() 工厂")
        elif "CookieScope::None" not in factory:
            violations.append(f"HttpRequest::{name}(): 必须保持 CookieScope::None")

    adapter = strip_comments(texts.get("adapter", ""))
    if not re.search(r"cookie\.name\(\)\.compare\(\s*\"JSESSIONID\"", adapter):
        violations.append("networkadapter.cpp: Session 白名单必须识别 JSESSIONID")
    if not re.search(r"CookieLoadControlAttribute\s*,\s*QNetworkRequest::Manual", adapter):
        violations.append("networkadapter.cpp: Session/None 必须关掉 QNAM 自动补 Cookie")
    if not re.search(r"CookieSaveControlAttribute\s*,\s*QNetworkRequest::Manual", adapter):
        violations.append(
            "networkadapter.cpp: Session/None 必须关掉回包 Set-Cookie 写入 Jar，"
            "否则匿名回包会覆盖登录态 JSESSIONID"
        )
    if not re.search(r"CookieScope::Full\s*\)\s*\{\s*return\s+request", adapter):
        violations.append("networkadapter.cpp: Full 作用域不得切 Manual")
    if not re.search(r"refreshAnonymousSession\s*\(\s*QNetworkReply", adapter):
        violations.append("networkadapter.cpp: 缺少 Session 回包刷新匿名快照的实现")
    if not re.search(r'rawHeaderPairs\s*\(\s*\)', adapter) or '"Set-Cookie"' not in adapter:
        violations.append("networkadapter.cpp: 必须从回包 Set-Cookie 读取换发的 JSESSIONID")
    if not re.search(r"CookieScope::Session\)\s*\{\s*refreshAnonymousSession", adapter):
        violations.append(
            "networkadapter.cpp: finish() 必须只对 Session 回包刷新快照，"
            "否则匿名探测会污染登录态"
        )
    # 匿名 JSESSIONID 快照：Session 只能用快照，快照为空失败关闭。
    set_headers = balanced_body_after(adapter, re.compile(r"void\s+NetworkAdapter::setHeaders\s*\("))
    session_branch = (balanced_body_after(set_headers, re.compile(r"CookieScope::Session\s*\)\s*\{"))
                      if set_headers else None)
    if session_branch is None:
        violations.append("networkadapter.cpp: setHeaders 缺少 Session 分支")
    else:
        if "anonymousSessionId()" not in session_branch:
            violations.append(
                "networkadapter.cpp: Session 必须只用匿名快照 anonymousSessionId()"
            )
        if "JSESSIONID=" not in session_branch:
            violations.append("networkadapter.cpp: Session 必须手动拼 JSESSIONID Cookie 头")
        if "sessionId.isEmpty()" not in session_branch or not re.search(r"\breturn\s*;", session_branch):
            violations.append(
                "networkadapter.cpp: 快照为空必须 fail-closed（不拼 Cookie 头即 return）"
            )
        # R1-B5.3：这两样一出现就是重新引入登录回退。
        if "cookieList" in session_branch or "cookie.value()" in session_branch:
            violations.append(
                "networkadapter.cpp: Session 分支禁止从 cookieList/Jar 回退 JSESSIONID"
            )

    refresh = balanced_body_after(adapter, re.compile(
        r"void\s+NetworkAdapter::refreshAnonymousSession\s*\("))
    if refresh is None:
        violations.append("networkadapter.cpp: 找不到 refreshAnonymousSession() 实现")
    else:
        for token in ("loginSessionId()", "hasLoginCookies()", "setAnonymousSessionId("):
            if token not in refresh:
                violations.append(
                    f"networkadapter.cpp: refreshAnonymousSession 必须用 {token} 拒绝回显登录值"
                )

    transport = strip_comments(texts.get("transport", ""))
    establish = balanced_body_after(transport, re.compile(
        r"void\s+HttpTransport::establishAnonymousSession\s*\("))
    if establish is None:
        violations.append("httptransport.cpp: 缺少 establishAnonymousSession() 实现")
    else:
        if not re.search(r"if\s*\(\s*!anonymousQuery\s*\|\|\s*!", establish):
            violations.append(
                "establishAnonymousSession(): 首行必须同时检查 anonymousQuery 与快照非空"
            )
        if "anonymousSessionId().isEmpty()" not in establish:
            violations.append(
                "establishAnonymousSession(): 必须检查匿名快照为空这个前提"
            )
        if not re.search(r"if\s*\(\s*!\s*m_bootstrap\.tryClaim\(\)\s*\)", establish):
            violations.append("establishAnonymousSession(): 必须 single-flight")
        if "anonymousSessionBootstrap(" not in establish or "LEFTTICKETINIT" not in establish:
            violations.append(
                "establishAnonymousSession(): 必须用零 Cookie 的 anonymousSessionBootstrap() 访问 LEFTTICKETINIT"
            )
        if "captureAnonymousSession()" in establish:
            violations.append(
                "establishAnonymousSession(): 禁止调用 captureAnonymousSession()（有 tk/uamtk 必然失败）"
            )
        if "setAnonymousSessionId(" not in establish:
            violations.append("establishAnonymousSession(): 必须从原始 Set-Cookie 写入匿名快照")

    bootstrap = body_of(re.compile(
        r"static\s+HttpRequest\s+anonymousSessionBootstrap\s*\([^)]*\)\s*\{(?P<body>.*?)\}",
        re.S,
    ), request)
    if bootstrap is None:
        violations.append("http_request.h: 缺少 anonymousSessionBootstrap() 工厂")
    else:
        for token in ("CookieScope::None", "RefererMode::Page", "RttMode::Skip"):
            if token not in bootstrap:
                violations.append(
                    f"HttpRequest::anonymousSessionBootstrap(): 必须设置 {token}"
                )

    main = strip_comments(texts.get("main", ""))
    if not (re.search(r"if\s*\(\s*anonymousQuery\s*\)\s*\{[^}]*establishAnonymousSession\(true\)",
                      main, re.S)
            or re.search(r"if\s*\(\s*anonymousQuery\s*\)\s*\{[^}]*establishAnonymousQuery\(\)",
                         main, re.S)):
        violations.append(
            "appruntime.cpp: 组合根只在 anonymous_query 为真时触发匿名引导"
        )
    if "setAnonymousQueryBootstrapApplier" not in main:
        violations.append("appruntime.cpp: 设置从关切到开时未接入匿名引导")

    cookieapi_h = strip_comments(texts.get("cookieapi_h", ""))
    for method in ("captureAnonymousSession", "anonymousSessionId", "clearAnonymousSession"):
        if method not in cookieapi_h:
            violations.append(f"cookieapi.h: 缺少 {method}() 匿名会话接口")
    if not re.search(r"setAnonymousSessionId\s*\(\s*const\s+QByteArray", cookieapi_h):
        violations.append(
            "cookieapi.h: 缺少 setAnonymousSessionId()——Session 回包换发的 JSESSIONID "
            "需要一个只写内存快照、不进 Jar 的入口"
        )
    cookieapi = strip_comments(texts.get("cookieapi", ""))
    capture_body = re.search(
        r"CookieAPI::captureAnonymousSession\s*\([^)]*\)\s*\{(?P<body>.*?)\n\}",
        cookieapi, re.S,
    )
    if capture_body is None:
        violations.append("cookieapi.cpp: 找不到 captureAnonymousSession() 实现")
    else:
        body = capture_body.group("body")
        if not re.search(r'"tk"\s*\|\|\s*name\s*==\s*"uamtk"', body) and "uamtk" not in body:
            violations.append("cookieapi.cpp: 捕获时必须检查登录态 Cookie（tk/uamtk）")
        if "JSESSIONID" not in body:
            violations.append("cookieapi.cpp: 捕获时必须识别 JSESSIONID")

    adapter_h = strip_comments(texts.get("adapter_h", ""))
    transport_h = strip_comments(texts.get("httptransport_h", ""))
    for label, text in (("networkadapter.h", adapter_h), ("httptransport.h", transport_h)):
        for method in ("captureAnonymousSession", "anonymousSessionId", "clearAnonymousSession"):
            if method not in text:
                violations.append(f"{label}: 缺少 {method}() 转发通道")

    adapter = strip_comments(texts.get("adapter", ""))
    if "defaultSessionCookieHostAllowed" not in adapter or "!allowed(url.host())" not in adapter:
        violations.append(
            "networkadapter.cpp: F26 Session Cookie 必须校验目标主机白名单（12306 精确匹配）")
    if "setSessionCookieHostAllowed" not in adapter_h:
        violations.append("networkadapter.h: 缺少 F26 的 Session Cookie 主机白名单注入缝")

    loginclient = strip_comments(texts.get("loginclient", ""))
    if "captureAnonymousSession()" not in loginclient:
        violations.append("loginclient.cpp: 登录流程未捕获匿名 JSESSIONID 快照")
    if "clearAnonymousSession()" not in loginclient:
        violations.append("loginclient.cpp: 登录态失效时未清空匿名快照")

    for key in ("queryticket", "midstation", "candidate"):
        source = strip_comments(texts.get(key, ""))
        if "queryCookieScope(" not in source:
            violations.append(f"{key} 的查询调用点必须按配置传 queryCookieScope()")

    keys = texts.get("config_keys", "")
    if "kQueryTicketAnonymousQuery" not in keys:
        violations.append("config_keys.h: 缺少 kQueryTicketAnonymousQuery")
    schema = texts.get("schema", "")
    if not re.search(r"\{\s*kQueryTicketAnonymousQuery\s*,\s*ConfigValueType::Bool", schema):
        violations.append("config_schema.cpp: 缺少匿名查询的 Bool schema 条目")
    bindings = texts.get("bindings", "")
    if "CFG_BOOL(kQueryTicketAnonymousQuery, userConfig.anonymousQuery)" not in bindings:
        violations.append("config_bindings.cpp: 匿名查询未绑定到 userConfig.anonymousQuery")
    user_config = texts.get("user_config", "")
    if not re.search(r"bool\s+anonymousQuery\s*=\s*false", user_config):
        violations.append("user_config.h: 缺少默认关闭的 anonymousQuery 字段")
    settings_ui = strip_comments(texts.get("settings_ui", ""))
    if "kQueryTicketAnonymousQuery" not in settings_ui:
        violations.append("generalsettingspage.cpp: 设置UI未接入匿名查询开关")

    net_test = strip_comments(texts.get("net_test", ""))
    for case in ("queryRequestCarriesSessionCookie", "sessionScopeFiltersLoginCookies",
                 "sessionReplyDoesNotPolluteLoginJar", "anonymousRequestOmitsCookie",
                 "anonymousBootstrapAfterRememberedLoginRestart",
                 "anonymousBootstrapSkippedWhenDisabledOrSnapshotPresent",
                 "anonymousBootstrapFailureFailsClosed",
                 "sessionScopeWithoutAnonymousSnapshotFailsClosed",
                 "sessionCookieHostWhitelistDropsCrossHost"):
        if case not in net_test:
            violations.append(f"tst_net.cpp: 缺少 {case} 用例")
    if "JSESSIONID=ABC123" not in net_test or "tk=LOGINTOKEN" not in net_test:
        violations.append("tst_net.cpp: 会话/登录态 Cookie 样本不完整")
    # Full/Session 必须用两个不同的 JSESSIONID 值，否则"匿名查询"名不副实。
    if "JSESSIONID=ANON1" not in net_test or "JSESSIONID=LOGIN9" not in net_test:
        violations.append("tst_net.cpp: 缺少匿名/登录两个不同的 JSESSIONID 样本")
    if "JSESSIONID=ANON2" not in net_test:
        violations.append("tst_net.cpp: 缺少匿名回包换发 JSESSIONID 的样本")
    if "captureAnonymousSession()" not in net_test:
        violations.append("tst_net.cpp: 未验证匿名 JSESSIONID 捕获契约")
    if "ANON2" not in net_test or "不得污染登录态 Jar" not in net_test:
        violations.append(
            "tst_net.cpp: 未验证匿名回包不污染登录态 Jar（Save=Manual 契约）"
        )

    classifier = strip_comments(texts.get("classifier", ""))
    if "12306响应异常" not in classifier:
        violations.append("reply_classifier.cpp: 真限流诊断日志被移除，故障将静默")
    if "网络可能存在问题" not in classifier:
        violations.append("reply_classifier.cpp: 限流判定词被移除")

    return violations


def fixture() -> dict[str, str]:
    return {
        "request": """
            enum class CookieScope { Full, Session, None };
            inline CookieScope queryCookieScope(bool anonymousQuery) {
                return anonymousQuery ? CookieScope::Session : CookieScope::Full;
            }
            static HttpRequest query(const QUrl &url, Headers headers = {}, CookieScope scope = CookieScope::Full) {
                HttpRequest r;
                r.url = url;
                r.cookies = scope;
                r.headers = std::move(headers);
                return r;
            }
            static HttpRequest anonymousSessionBootstrap(const QUrl &url) {
                HttpRequest r;
                r.cookies = CookieScope::None;
                r.referer = RefererMode::Page;
                r.rtt = RttMode::Skip;
                return r;
            }
            static HttpRequest anonymousGet(const QUrl &url) {
                HttpRequest r;
                r.cookies = CookieScope::None;
                return r;
            }
            static HttpRequest anonymousPost(const QUrl &url, const core::RequestParams &p) {
                HttpRequest r;
                r.cookies = CookieScope::None;
                return r;
            }
        """,
        "adapter": """
            bool defaultSessionCookieHostAllowed(const QString &host) { return host == "kyfw.12306.cn"; }
            bool isSessionCookie(const QNetworkCookie &cookie) {
                return cookie.name().compare("JSESSIONID", Qt::CaseInsensitive) == 0;
            }
            void NetworkAdapter::setHeaders(...) {
                if (cookies == net::http::CookieScope::Session) {
                    QByteArray sessionId = anonymousSessionId();
                    if (sessionId.isEmpty()) {
                        return;
                    }
                    if (!allowed(url.host())) {
                        return;
                    }
                    request.setRawHeader("Cookie", "JSESSIONID=" + sessionId);
                    return;
                }
            }
            void NetworkAdapter::refreshAnonymousSession(QNetworkReply *reply) const {
                const QByteArray loginSessionId = jar->loginSessionId();
                const bool hasLoginCookies = jar->hasLoginCookies();
                for (const auto &pair : reply->rawHeaderPairs()) {
                    if (pair.first.compare("Set-Cookie", Qt::CaseInsensitive) != 0) { continue; }
                    const QList<QNetworkCookie> parsed = QNetworkCookie::parseCookies(pair.second);
                    for (const QNetworkCookie &cookie : parsed) {
                        if (isSessionCookie(cookie) && !cookie.value().isEmpty()) {
                            if (next == loginSessionId) { return; }
                            jar->setAnonymousSessionId(cookie.value());
                            return;
                        }
                    }
                }
            }
            QNetworkRequest NetworkAdapter::applyCookieScope(const QNetworkRequest &request, CookieScope cookies) {
                if (cookies == net::http::CookieScope::Full) { return request; }
                adjusted.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
                adjusted.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
                return adjusted;
            }
            void NetworkAdapter::finish(QNetworkReply *reply) {
                const net::http::CookieScope cookies = replyScopes.take(reply);
                if (cookies == net::http::CookieScope::Session) {
                    refreshAnonymousSession(reply);
                }
            }
        """,
        "adapter_h": """
            bool captureAnonymousSession();
            QByteArray anonymousSessionId() const;
            void clearAnonymousSession();
            void setSessionCookieHostAllowed(SessionCookieHostAllowed predicate);
        """,
        "cookieapi_h": """
            bool captureAnonymousSession();
            QByteArray anonymousSessionId() const;
            void setAnonymousSessionId(const QByteArray &id) { m_anonymousSessionId = id; }
            void clearAnonymousSession();
        """,
        "cookieapi": """
bool CookieAPI::captureAnonymousSession() {
    for (const QNetworkCookie &cookie : cookies) {
        const QByteArray name = cookie.name().toLower();
        if (name == "tk" || name == "uamtk") { return false; }
    }
    for (const QNetworkCookie &cookie : cookies) {
        if (cookie.name().compare("JSESSIONID", Qt::CaseInsensitive) == 0) {
            m_anonymousSessionId = cookie.value();
            return true;
        }
    }
    return false;
}
        """,
        "httptransport_h": """
            bool captureAnonymousSession();
            QByteArray anonymousSessionId() const;
            void clearAnonymousSession();
            void establishAnonymousSession(bool anonymousQuery);
        """,
        "transport": """
            void HttpTransport::establishAnonymousSession(bool anonymousQuery) {
                if (!anonymousQuery || !networkAdapter.anonymousSessionId().isEmpty()) {
                    return;
                }
                if (!m_bootstrap.tryClaim()) { return; }
                const QUrl url(QStringLiteral(LEFTTICKETINIT));
                send(net::http::HttpRequest::anonymousSessionBootstrap(url), [this](QNetworkReply *reply) {
                    m_bootstrap.release();
                    for (const auto &pair : reply->rawHeaderPairs()) {
                        if (pair.first.compare("Set-Cookie", Qt::CaseInsensitive) != 0) { continue; }
                        networkAdapter.setAnonymousSessionId(pair.second);
                        return;
                    }
                });
            }
        """,
        "main": """
            const bool anonymousQuery = store.value(kQueryTicketAnonymousQuery, false).toBool();
            stack->executor()->post([stack, anonymousQuery]() {
                if (anonymousQuery) {
                    stack->establishAnonymousSession(true);
                }
            });
            mainWindow->setAnonymousQueryBootstrapApplier(establishAnonymousQuery);
        """,
        "loginclient": """
            void LoginClient::initLoginCookieReply(QNetworkReply *reply) {
                http().checkReplyOk(reply);
                http().captureAnonymousSession();
            }
            QObject::connect(this, &ILoginService::loginStateLost, this, [this]() {
                http().clearAnonymousSession();
            });
        """,
        "net_test": """
            void queryRequestCarriesSessionCookie() {
                server.enqueue({200, "JSESSIONID=ABC123; Path=/; HttpOnly"});
            }
            void sessionScopeFiltersLoginCookies() {
                server.enqueue({200, "JSESSIONID=ANON1; Path=/; HttpOnly"});
                http.captureAnonymousSession();
                server.enqueue({200, "tk=LOGINTOKEN; Path=/; HttpOnly"});
                server.enqueue({200, "JSESSIONID=LOGIN9; Path=/; HttpOnly"});
            }
            void sessionReplyDoesNotPolluteLoginJar() {
                server.enqueue({200, "JSESSIONID=ANON2; Path=/; HttpOnly"});
                QVERIFY2(fullCookie.contains("JSESSIONID=LOGIN9"),
                         "匿名回包不得污染登录态 Jar");
            }
            void anonymousRequestOmitsCookie() {}
            void anonymousBootstrapAfterRememberedLoginRestart() {}
            void anonymousBootstrapSkippedWhenDisabledOrSnapshotPresent() {}
            void anonymousBootstrapFailureFailsClosed() {}
            void sessionScopeWithoutAnonymousSnapshotFailsClosed() {}
            void sessionCookieHostWhitelistDropsCrossHost() {}
        """,
        "classifier": """
            _("%1: 12306响应异常，可能此设备已暂时被限制访问").arg(url);
            const bool limited = content.contains("网络可能存在问题，请您重试一下");
        """,
        "config_keys": 'constexpr const char *kQueryTicketAnonymousQuery = "query_ticket/anonymous_query";',
        "schema": "{ kQueryTicketAnonymousQuery, ConfigValueType::Bool, QVariant(false) },",
        "bindings": "CFG_BOOL(kQueryTicketAnonymousQuery, userConfig.anonymousQuery),",
        "user_config": "bool anonymousQuery = false;",
        "settings_ui": "store.setValue(core::kQueryTicketAnonymousQuery, checked);",
        "queryticket": "HttpRequest::query(url, headers, queryCookieScope(uc.anonymousQuery))",
        "midstation": "HttpRequest::query(url, headers, queryCookieScope(uc.anonymousQuery))",
        "candidate": "HttpRequest::query(url, headers, queryCookieScope(uc.anonymousQuery))",
    }


def selftest() -> bool:
    good = fixture()
    if check_texts(good):
        print("SELFTEST: good fixture unexpectedly failed")
        print(check_texts(good))
        return False

    variants = [
        ("query() 回退成 None", "request",
         "r.cookies = scope;", "r.cookies = CookieScope::None;"),
        ("配置映射回退成 None", "request",
         "? CookieScope::Session : CookieScope::Full",
         "? CookieScope::Session : CookieScope::None"),
        ("匿名工厂丢失匿名", "request",
         "r.cookies = CookieScope::None;\n                return r;\n            }\n            static HttpRequest anonymousPost",
         "return r;\n            }\n            static HttpRequest anonymousPost"),
        ("adapter 丢掉 Load=Manual", "adapter",
         "adjusted.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);\n", ""),
        ("adapter 丢掉 Save=Manual", "adapter",
         "adjusted.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);\n", ""),
        ("回包刷新快照被删", "adapter",
         "refreshAnonymousSession(reply);", "ignoreReply(reply);"),
        ("F26 主机白名单被删", "adapter",
         "if (!allowed(url.host())) {\n                        return;\n                    }\n", ""),
        ("快照刷新入口被删", "cookieapi_h",
         "void setAnonymousSessionId(const QByteArray &id)", "void setStub(const QByteArray &id)"),
        ("防污染测试被删", "net_test",
         "void sessionReplyDoesNotPolluteLoginJar()", "void obsoleteCase()"),
        ("配置绑定丢失", "bindings",
         "CFG_BOOL(kQueryTicketAnonymousQuery, userConfig.anonymousQuery)",
         "CFG_BOOL(kUnrelated, unrelated)"),
        ("三态测试被删", "net_test",
         "void sessionScopeFiltersLoginCookies()", "void obsoleteCase()"),
        ("Session 不再用匿名快照", "adapter",
         "QByteArray sessionId = anonymousSessionId();", "QByteArray sessionId;"),
        ("匿名快照接口被删", "cookieapi_h",
         "bool captureAnonymousSession();", "bool captureStub();"),
        ("登录流程不再清空快照", "loginclient",
         "http().clearAnonymousSession();", "http().resetRefererUrl();"),
        ("引导工厂丢失 None", "request",
         "r.cookies = CookieScope::None;\n                r.referer = RefererMode::Page;",
         "r.referer = RefererMode::Page;"),
        ("Session 回退 Jar 值", "adapter",
         "if (sessionId.isEmpty()) {\n                        return;\n                    }",
         "if (sessionId.isEmpty()) {\n                        sessionId = cookieList.value(0).value();\n                    }"),
        ("快照刷新接受登录回显", "adapter",
         "const QByteArray loginSessionId = jar->loginSessionId();",
         "const QByteArray loginSessionId;"),
        ("引导漏判配置开关", "transport", "!anonymousQuery || ", ""),
        ("引导失去 single-flight", "transport",
         "if (!m_bootstrap.tryClaim()) { return; }", "if (false) { return; }"),
        ("组合根无条件引导", "main", "if (anonymousQuery) {", "if (true) {"),
        ("开关变更未接引导", "main", "setAnonymousQueryBootstrapApplier", "setUnusedApplier"),
        ("引导用例被删", "net_test",
         "void anonymousBootstrapAfterRememberedLoginRestart()", "void obsoleteBootstrapCase()"),
    ]
    for title, key, old, new in variants:
        bad = dict(good)
        bad[key] = good[key].replace(old, new)
        if not check_texts(bad):
            print(f"SELFTEST: missed {title}")
            return False

    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="检查余票查询 Cookie 三态契约")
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
        print(f"QUERY COOKIE VIOLATIONS ({len(violations)})\n")
        for reason in violations:
            print(f"  {reason}")
        return 1
    print("OK: 查询 Cookie 三态完整，匿名查询开关贯穿配置与UI，真匿名探测仍不带 Cookie")
    return 0


if __name__ == "__main__":
    sys.exit(main())
