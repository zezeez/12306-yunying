#!/usr/bin/env python3
"""固定三条运行日志的诊断契约，防止误报与误导信息回归。

1. querypanel.cpp 站名查不到时必须打印实际参与查询的站名，而不是配置旧值；
   交换按钮处必须用交换后的 fromName/toName。
2. queryticket.cpp 的 leftTicketInitReply() 读的是 HTML 正文，必须走
   checkReplyOk() + readAll()，不能再把 text/html 交给 parseJson() 误报。
3. LoginClient::advance() 的 Rejected 日志必须带状态名与事件名，
   且两个名字函数要覆盖全部枚举值。
4. 会话失效只有一个出口 publishLoginStateLost(bool allowReprobe)：自检
   SessionLost 传 false 只发事实不重探；保活回包传 true，经排队与
   canBeginConf() 守卫才重探 conf，不能打断正在跑的登录流程。
5. 日志时间戳必须在 LogBus::post()（生产端）取并随信号传给 LogDock：
   跨线程 QueuedConnection 会排队，界面收到消息再取当前时间会产生假间隔。

Run:  python scripts/check_log_diagnostics.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

FILES = {
    "panel": "src/app/views/widgets/querypanel.cpp",
    "dir_h": "include/core/domain/station_directory.h",
    "dir_cpp": "src/core/domain/station_directory.cpp",
    "dir_test": "tests/core/description/tst_train_description.cpp",
    "query": "src/net/query/queryticket.cpp",
    "client": "src/net/login/loginclient.cpp",
    "stack": "src/net/networkstack.cpp",
    "fsm_h": "include/core/login/login_fsm.h",
    "fsm_cpp": "src/core/login/login_fsm.cpp",
    "test": "tests/core/loginfsm/tst_loginfsm.cpp",
    "bus_h": "include/core/log/log_bus.h",
    "bus_cpp": "src/core/log/log_bus.cpp",
    "dock_cpp": "src/app/views/widgets/logdock.cpp",
}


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


def body_of(text: str, signature: str) -> str | None:
    match = re.search(signature, text)
    return function_body(text, match.end() - 1) if match else None


def strip_comments(code: str) -> str:
    return re.sub(r"//[^\n]*|/\*[\s\S]*?\*/", "", code)


def check_texts(texts: dict[str, str]) -> list[str]:
    problems: list[str] = []

    panel = texts.get("panel", "")
    for handler in ("onFromEdited", "onToEdited", "onSwapClicked"):
        body = body_of(panel, rf"void QueryPanel::{handler}\s*\([^)]*\)\s*\{{")
        if body is None:
            problems.append(f"querypanel.cpp: 缺少 {handler}()")
            continue
        body = strip_comments(body)
        for line in body.splitlines():
            if "站点名称是否正确" not in line and ".arg(" not in line:
                continue
            if re.search(r"\.arg\(uc\.sta(From|To)Name\)", body):
                problems.append(f"{handler}(): 错误提示仍在使用配置旧值 uc.sta*Name")
        if handler == "onFromEdited" and ".arg(name)" not in body:
            problems.append("onFromEdited(): 错误提示没有打印实际输入 name")
        if handler == "onSwapClicked":
            for var in ("fromName", "toName"):
                if f".arg({var})" not in body:
                    problems.append(f"onSwapClicked(): 错误提示没有打印交换后的 {var}")

        # 目录异步加载：空目录时 codeByName 查不到是启动时序，不是用户输入错误。
        # 三个入口都必须走可区分的解析结果，并在"目录未就绪"分支提前返回，
        # 不能再把合法站名（例如配置里恢复出来的广州北）误报成"未找到站点代码"。
        if "resolveStationCode(" not in body:
            problems.append(f"{handler}(): 未使用 resolveStationCode() 区分目录未就绪与站名不存在")
        if "StationCodeStatus::DirectoryNotReady" not in body:
            problems.append(f"{handler}(): 缺少 DirectoryNotReady 分支")
        not_ready_at = body.find("StationCodeStatus::DirectoryNotReady")
        missing_at = body.find("StationCodeStatus::Missing")
        if not_ready_at < 0 or (missing_at >= 0 and not_ready_at > missing_at):
            problems.append(f"{handler}(): 目录未就绪分支必须在 Missing 判定之前")

    dir_h = texts.get("dir_h", "")
    for fragment in ("enum class StationCodeStatus", "Empty", "DirectoryNotReady",
                     "Found", "Missing", "StationCodeResolution",
                     "resolveStationCode("):
        if fragment not in dir_h:
            problems.append(f"station_directory.h: 缺少可区分解析契约（{fragment}）")

    dir_cpp = texts.get("dir_cpp", "")
    resolver = body_of(dir_cpp, r"StationCodeResolution resolveStationCode\s*\([^)]*\)\s*\{")
    if resolver is None:
        problems.append("station_directory.cpp: 缺少 resolveStationCode() 实现")
    else:
        resolver = strip_comments(resolver)
        if "dir.isEmpty()" not in resolver:
            problems.append("resolveStationCode(): 未把空目录判为 DirectoryNotReady")
        if "codeByName.value(" not in resolver:
            problems.append("resolveStationCode(): 未通过 codeByName 解析三字码")

    dir_test = texts.get("dir_test", "")
    for case in ("stationCodeDistinguishesDirectoryNotReadyFromMissing",
                 "stationCodeResolvesKnownName"):
        if case not in dir_test:
            problems.append(f"station_directory 测试缺少 {case} 用例")

    query = texts.get("query", "")
    init = body_of(query, r"void QueryTicket::leftTicketInitReply\s*\([^)]*\)\s*\{")
    if init is None:
        problems.append("queryticket.cpp: 缺少 leftTicketInitReply()")
    else:
        init = strip_comments(init)
        if "checkReplyOk(reply)" not in init:
            problems.append("leftTicketInitReply(): 未使用 checkReplyOk() 做传输层检查")
        if "reply->readAll()" not in init:
            problems.append("leftTicketInitReply(): 未直接读取 HTML 正文")
        if "replyIsOk(" in init or "parseJson(" in init:
            problems.append("leftTicketInitReply(): 仍在用 JSON 解析器处理 HTML")
        if "station_name.js?station_version=" not in init:
            problems.append("leftTicketInitReply(): 版本号提取逻辑丢失")

    client = texts.get("client", "")
    advance = body_of(client, r"(?:void|bool)\s+LoginClient::advance\s*\([^)]*\)\s*\{")
    if advance is None:
        problems.append("loginclient.cpp: 缺少 advance()")
    else:
        if "当前登录状态不接受该步骤" not in advance:
            problems.append("advance(): 缺少 Rejected 诊断日志")
        if "loginFlowStateName(" not in advance or "loginFlowEventName(" not in advance:
            problems.append("advance(): 诊断日志缺少状态名或事件名")

    init_reply = body_of(client, r"void LoginClient::initMy12306ApiReply\s*\([^)]*\)\s*\{")
    if init_reply is None:
        problems.append("loginclient.cpp: 缺少 initMy12306ApiReply()")
    else:
        init_reply = strip_comments(init_reply)
        if "reportSessionLost()" not in init_reply:
            problems.append("initMy12306ApiReply(): 未通过统一出口发布真失效")
        if re.search(r"\badvance\s*\(", init_reply):
            problems.append("initMy12306ApiReply(): 回包里不得直接派 BeginConf")

    publish = body_of(client, r"void LoginClient::reportSessionLost\s*\(\s*\)\s*\{")
    if publish is None:
        problems.append("loginclient.cpp: 缺少统一出口 reportSessionLost()")
    else:
        publish = strip_comments(publish)
        if "emit loginStateLost()" not in publish:
            problems.append("reportSessionLost(): 未发布会话失效事实")
        if "QMetaObject::invokeMethod" not in publish or "canBeginConf()" not in publish:
            problems.append("reportSessionLost(): 重探必须排队且受 canBeginConf() 守卫")
    edge = re.search(r"attach\(LoginCheckingUam,\s*LoginFlowEvent::SessionLost", client)
    if edge is None:
        problems.append("loginclient.cpp: 缺少 LoginCheckingUam/SessionLost 边")
    else:
        brace = client.find("{", edge.end())
        edge_body = strip_comments(function_body(client, brace) if brace != -1 else "")
        for forbidden in ("reportSessionLost(", "emit loginStateLost", "getLoginConf("):
            if forbidden in edge_body:
                problems.append(
                    f"SessionLost 自检结论不得调用 {forbidden}——未登录是稳定状态，非失效"
                )

    stack = texts.get("stack", "")
    lost_handler = re.search(
        r"connect\s*\([^;]*?loginStateLost[^;]*?\[this\]\(\)\s*\{", stack, re.S)
    if lost_handler is None:
        problems.append("networkstack.cpp: 缺少 loginStateLost handler")
    elif "getLoginConf(" in strip_comments(
            function_body(stack, lost_handler.end() - 1)):
        problems.append("networkstack.cpp: 不得重复驱动 getLoginConf()")

    fsm_h = texts.get("fsm_h", "")
    for decl in ("loginFlowEventName", "loginFlowStateName"):
        if not re.search(rf"const char \*{decl}\s*\(", fsm_h):
            problems.append(f"login_fsm.h: 缺少 {decl}() 声明")
    if "canBeginConf()" not in fsm_h:
        problems.append("login_fsm.h: 缺少 canBeginConf() 入口守卫")

    fsm_cpp = texts.get("fsm_cpp", "")
    for fn in ("loginFlowEventName", "loginFlowStateName"):
        body = body_of(fsm_cpp, rf"const char \*{fn}\s*\([^)]*\)\s*\{{")
        if body is None:
            problems.append(f"login_fsm.cpp: 缺少 {fn}() 实现")
            continue
        case_count = len(re.findall(r"\bcase\s+\w+(?:::\w+)?\s*:", body))
        if case_count < 16:
            problems.append(f"{fn}(): case 覆盖不足（{case_count}）")

    test = texts.get("test", "")
    for case in ("diagnosticNamesCoverAllStatesAndEvents", "beginConfOnlyFromIdleOrTerminal"):
        if case not in test:
            problems.append(f"loginfsm 测试缺少 {case} 用例")

    bus_h = texts.get("bus_h", "")
    signal = re.search(r"void\s+messageLogged\s*\(([^)]*)\)\s*;", bus_h)
    if signal is None:
        problems.append("log_bus.h: 缺少 messageLogged 信号声明")
    else:
        params = signal.group(1)
        if "QDateTime" not in params or "timestamp" not in params:
            problems.append("log_bus.h: messageLogged 必须携带生产端 timestamp(QDateTime)")

    bus_cpp = texts.get("bus_cpp", "")
    post = body_of(bus_cpp, r"void\s+LogBus::post\s*\([^)]*\)\s*\{")
    if post is None:
        problems.append("log_bus.cpp: 缺少 LogBus::post() 实现")
    else:
        post = strip_comments(post)
        if "QDateTime::currentDateTime()" not in post:
            problems.append("LogBus::post(): 时间戳必须在生产端取（QDateTime::currentDateTime()）")
        emit = re.search(r"messageLogged\s*\(([^)]*)\)", post)
        # T6：emit 可能被排到 LogBus 自己的线程（内部收口），生产端时间戳以局部
        # QDateTime 变量随信号发出。接受 `QDateTime xxx = ...currentDateTime()` +
        # emit messageLogged(xxx, ...) 这一等价形式，仍强制时间戳生产端取、随信号传。
        ts_var = re.search(r"QDateTime\s+(\w+)\s*=\s*QDateTime::currentDateTime\(\)", post)
        if emit is None:
            problems.append("LogBus::post(): 未发出 messageLogged 信号")
        elif "QDateTime" not in emit.group(1) and not (ts_var and ts_var.group(1) in emit.group(1)):
            problems.append("LogBus::post(): 未把生产端时间戳作为 QDateTime 参数随 messageLogged 发出")

    dock_cpp = texts.get("dock_cpp", "")
    on_msg = body_of(dock_cpp, r"void\s+LogDock::onBusMessage\s*\([^)]*\)\s*\{")
    if on_msg is None:
        problems.append("logdock.cpp: 缺少 LogDock::onBusMessage() 槽")
    else:
        # 诊断开关里允许用 currentDateTime() 算排队延迟，但日志正文必须用传入的 timestamp。
        # 若有人改回 stampedLine(QDateTime::currentDateTime(), ...) 则为回归。
        if re.search(r"stampedLine\s*\(\s*QDateTime::currentDateTime\s*\(", strip_comments(on_msg)):
            problems.append("LogDock::onBusMessage(): 不得重新取当前时间当日志时间戳")
        if "stampedLine(timestamp" not in strip_comments(on_msg):
            problems.append("LogDock::onBusMessage(): 未使用信号传入的 timestamp 格式化日志")
    wire = body_of(dock_cpp, r"void\s+LogDock::wireLogBus\s*\([^)]*\)\s*\{")
    if wire is None or "onBusMessage" not in wire or "QueuedConnection" not in wire:
        problems.append("logdock.cpp: wireLogBus() 必须把 messageLogged 连到 onBusMessage(QueuedConnection)")
    return problems


def selftest() -> bool:
    good = {
        "panel": """
            void QueryPanel::onFromEdited() {
                const QString name = m_fromLe->text().trimmed();
                const StationCodeResolution r = resolveStationCode(*m_directory, name);
                if (r.status == StationCodeStatus::DirectoryNotReady) {
                    postLog(_("尚未加载 '%1'").arg(name));
                    return;
                }
                if (r.status == StationCodeStatus::Missing) {
                    postLog(_("错误 '%1'").arg(name));
                    return;
                }
            }
            void QueryPanel::onToEdited() {
                const QString name = m_toLe->text().trimmed();
                const StationCodeResolution r = resolveStationCode(*m_directory, name);
                if (r.status == StationCodeStatus::DirectoryNotReady) {
                    postLog(_("尚未加载 '%1'").arg(name));
                    return;
                }
                if (r.status == StationCodeStatus::Missing) {
                    postLog(_("错误 '%1'").arg(name));
                    return;
                }
            }
            void QueryPanel::onSwapClicked() {
                const QString fromName = uc.staToName;
                const QString toName = uc.staFromName;
                const StationCodeResolution fr = resolveStationCode(*m_directory, fromName);
                const StationCodeResolution tr = resolveStationCode(*m_directory, toName);
                if (fr.status == StationCodeStatus::DirectoryNotReady
                    || tr.status == StationCodeStatus::DirectoryNotReady) return;
                if (fr.status == StationCodeStatus::Missing)
                    postLog(_("错误 '%1'").arg(fromName));
                if (tr.status == StationCodeStatus::Missing)
                    postLog(_("错误 '%1'").arg(toName));
            }
        """,
        "dir_h": """
            enum class StationCodeStatus { Empty, DirectoryNotReady, Found, Missing };
            struct StationCodeResolution { StationCodeStatus status; QString code; };
            StationCodeResolution resolveStationCode(const StationDirectory &dir, const QString &name);
        """,
        "dir_cpp": """
            StationCodeResolution resolveStationCode(const StationDirectory &dir, const QString &name) {
                if (dir.isEmpty() || name.isEmpty()) return {StationCodeStatus::DirectoryNotReady, {}};
                const QString code = dir.codeByName.value(name);
                return code.isEmpty() ? StationCodeStatus::Missing : StationCodeStatus::Found;
            }
        """,
        "dir_test": """
            void stationCodeDistinguishesDirectoryNotReadyFromMissing() {}
            void stationCodeResolvesKnownName() {}
        """,
        "query": """
            void QueryTicket::leftTicketInitReply(QNetworkReply *reply) {
                const core::ReplyResult replyCheck = http().checkReplyOk(reply);
                if (replyCheck.isOk()) r = QString::fromUtf8(reply->readAll());
                QString k(_("station_name.js?station_version="));
            }
        """,
        "client": """
            void LoginClient::advance(LoginFlowEvent event) {
                logMessage(_("当前登录状态不接受该步骤，已忽略：state=%1 event=%2")
                    .arg(loginFlowStateName(m_flow.state()), loginFlowEventName(event)));
            }
            void LoginClient::reportSessionLost() {
                emit loginStateLost();
                QMetaObject::invokeMethod(this, [this]() {
                    if (m_flow.canBeginConf()) advance(LoginFlowEvent::BeginConf);
                }, Qt::QueuedConnection);
            }
            void LoginClient::setupFlow() {
                attach(LoginCheckingUam, LoginFlowEvent::SessionLost, LoginIdle, [this](LoginContext &) {
                    m_keepLoginTimer.stop();
                });
            }
            void LoginClient::initMy12306ApiReply(QNetworkReply *reply) {
                reportSessionLost();
            }
        """,
        "stack": """
            connect(m_login.get(), &ILoginService::loginStateLost, this, [this]() {
                if (m_orderFlow && m_orderFlow->isBusy()) m_orderFlow->handleError();
            });
        """,
        "fsm_h": ("const char *loginFlowEventName(LoginFlowEvent event); "
                  "const char *loginFlowStateName(LoginFlowState state); "
                  "bool canBeginConf() const;"),
        "fsm_cpp": """
            const char *loginFlowEventName(LoginFlowEvent event) {
                switch (event) {
                case LoginFlowEvent::None: return "None";
                case LoginFlowEvent::BeginConf: return "BeginConf";
                case LoginFlowEvent::BeginPassword: return "BeginPassword";
                case LoginFlowEvent::BeginSms: return "BeginSms";
                case LoginFlowEvent::BeginQr: return "BeginQr";
                case LoginFlowEvent::RefreshQr: return "RefreshQr";
                case LoginFlowEvent::RetryQr: return "RetryQr";
                case LoginFlowEvent::PollQr: return "PollQr";
                case LoginFlowEvent::Succeeded: return "Succeeded";
                case LoginFlowEvent::UamPrechecked: return "UamPrechecked";
                case LoginFlowEvent::NeedUam: return "NeedUam";
                case LoginFlowEvent::NeedSms: return "NeedSms";
                case LoginFlowEvent::QrConfirmed: return "QrConfirmed";
                case LoginFlowEvent::QrExpired: return "QrExpired";
                case LoginFlowEvent::NoSession: return "NoSession";
                case LoginFlowEvent::SessionLost: return "SessionLost";
                case LoginFlowEvent::BeginLogout: return "BeginLogout";
                case LoginFlowEvent::Failed: return "Failed";
                default: return "Unknown";
                }
            }
            const char *loginFlowStateName(LoginFlowState state) {
                switch (state) {
                case LoginIdle: return "LoginIdle";
                case LoginProbingConf: return "LoginProbingConf";
                case LoginCheckingUam: return "LoginCheckingUam";
                case LoginSubmittingPassword: return "LoginSubmittingPassword";
                case LoginSubmittingUam: return "LoginSubmittingUam";
                case LoginSubmittingSms: return "LoginSubmittingSms";
                case LoginWaitingSms: return "LoginWaitingSms";
                case LoginEstablishingSession: return "LoginEstablishingSession";
                case LoginFetchingToken: return "LoginFetchingToken";
                case LoginAuthorizingClient: return "LoginAuthorizingClient";
                case LoginFetchingQr: return "LoginFetchingQr";
                case LoginPollingQr: return "LoginPollingQr";
                case LoginLoggingOut: return "LoginLoggingOut";
                case LoginSucceeded: return "LoginSucceeded";
                case LoginFailed: return "LoginFailed";
                case LoginCancelled: return "LoginCancelled";
                }
                return "Unknown";
            }
        """,
        "test": ("void LoginFlowTest::diagnosticNamesCoverAllStatesAndEvents() {} "
                 "void LoginFlowTest::beginConfOnlyFromIdleOrTerminal() {}"),
        "bus_h": "signals: void messageLogged(const QDateTime &timestamp, const QString &message);",
        "bus_cpp": """
            void LogBus::post(const QString &message) {
                emit messageLogged(QDateTime::currentDateTime(), message);
            }
        """,
        "dock_cpp": """
            void LogDock::onBusMessage(const QDateTime &timestamp, const QString &text) {
                const QString line = stampedLine(timestamp, text);
                appendPlainLine(m_browser, line, kNormalLogColor);
            }
            void LogDock::wireLogBus(core::LogBus *bus) {
                connect(bus, &core::LogBus::messageLogged, this, &LogDock::onBusMessage,
                        Qt::QueuedConnection);
            }
        """,
    }
    if check_texts(good):
        print(f"SELFTEST: false positive on clean sources: {check_texts(good)}")
        return False

    bad = dict(good)
    bad["panel"] = good["panel"].replace('.arg(name)', '.arg(uc.staFromName)', 1)
    if not check_texts(bad):
        print("SELFTEST: missed stale station name in error log")
        return False

    bad = dict(good)
    bad["query"] = good["query"].replace("checkReplyOk(reply)", "replyIsOk(reply, varMap)")
    if not check_texts(bad):
        print("SELFTEST: missed JSON parser on HTML reply")
        return False

    bad = dict(good)
    bad["client"] = good["client"].replace("loginFlowEventName(event)", "")
    if not check_texts(bad):
        print("SELFTEST: missed missing event name in diagnostic log")
        return False

    bad = dict(good)
    bad["client"] = good["client"].replace(
        "reportSessionLost();",
        "reportSessionLost(); advance(LoginFlowEvent::BeginConf);")
    if not check_texts(bad):
        print("SELFTEST: missed direct BeginConf in keep-alive reply")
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
    bad["stack"] = good["stack"].replace(
        "m_orderFlow->handleError();",
        "m_orderFlow->handleError(); m_login->getLoginConf();")
    if not check_texts(bad):
        print("SELFTEST: missed duplicate conf restart in NetworkStack")
        return False

    bad = dict(good)
    bad["dock_cpp"] = good["dock_cpp"].replace(
        "stampedLine(timestamp, text)",
        "stampedLine(QDateTime::currentDateTime(), text)")
    if not check_texts(bad):
        print("SELFTEST: missed timestamp taken at display time in LogDock")
        return False

    bad = dict(good)
    bad["bus_h"] = good["bus_h"].replace(
        "const QDateTime &timestamp, ", "")
    if not check_texts(bad):
        print("SELFTEST: missed timestamp dropped from messageLogged signal")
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
        print(f"LOG DIAGNOSTIC VIOLATIONS ({len(violations)})\n")
        for reason in violations:
            print(f"  {reason}")
        return 1
    print("OK: 站名提示、HTML 正文读取与登录状态机诊断日志均符合契约")
    return 0


if __name__ == "__main__":
    sys.exit(main())
