#include "net/login/loginclient.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMetaObject>
#include <QNetworkReply>
#include <QTimer>
#include <QUrl>

#include "core/config/config_keys.h"
#include "core/domain/literals.h"
#include "core/login/login_flow.h"
#include "core/session/loginconf.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "net/query/queryprotocolstate.h"
#include "net/transport/httptransport.h"

using net::http::HttpRequest;

using namespace core::loginflow;
using core::orderflow::DispatchResult;

namespace {
// 扫码取码失败的最多重试次数；配合 1s 递增退避，避免无上限地立刻重发。
constexpr int kMaxQrCodeRetries = 3;

bool retriableQrError(QNetworkReply *reply)
{
    if (reply == nullptr || reply->error() == QNetworkReply::NoError) {
        return false;
    }
    const QNetworkReply::NetworkError error = reply->error();
    return error != QNetworkReply::HostNotFoundError &&
           error != QNetworkReply::TimeoutError;
}

} // namespace

LoginClient::LoginClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                         SessionData &session, net::QueryProtocolState &state)
    : ILoginService()
    , net::ProtocolClient(http, metrics, log)
    , m_session(session)
    , m_state(state)
{
    m_keepLoginTimer.setInterval(5 * 60 * 1000);
    QObject::connect(&m_keepLoginTimer, &QTimer::timeout, this, &LoginClient::keepLogin);

    // 扫码轮询定时器属于本对象（协议线程），singleShot：每次到点只发一次
    // PollQr 事件，下一次何时排由状态机的 ScheduleQrPoll 动作根据退避决定。
    m_qrPollTimer.setSingleShot(true);
    QObject::connect(&m_qrPollTimer, &QTimer::timeout, this, [this]() {
        advance(LoginFlowEvent::PollQr);
    });

    // N18/N30：取码退避定时器成员化。singleShot，回调冻结排定时轮次与状态——
    // 切页/注销/新一轮后 m_round 代次 已变或状态已离开取码态，陈旧回调直接丢弃。
    m_qrRetryTimer.setSingleShot(true);
    QObject::connect(&m_qrRetryTimer, &QTimer::timeout, this, [this]() {
        if (isStaleRound(m_qrRetry.value()) || m_flow.state() != LoginFetchingQr) {
            return;
        }
        advance(LoginFlowEvent::RetryQr);
    });

    // 这两个类型要跨线程送到界面线程：排队连接必须先注册过。
    qRegisterMetaType<core::LoginStage>("core::LoginStage");
    qRegisterMetaType<core::QrCodePayload>("core::QrCodePayload");
    qRegisterMetaType<LoginFlowState>("core::loginflow::LoginFlowState");

    // 失败/取消只有一个收尾出口：停保活、收起扫码 loading、写失败日志。
    m_flow.setTerminalHandler([this](LoginFlowState state, core::FailureCategory category) {
        m_keepLoginTimer.stop();
        cancelQrPoll(m_context);   // 内含 cancelQrRetry()
        emit qrCodeLoadingChanged(false);
        if (state == LoginFailed) {
            // N31/N62：终态失败是唯一的失败事实出口，必须有类别与非空文案。
            // webLogin/logout/超时等路径此前不设 failureDetail，导致静默失败、
            // busy 永不复位（按钮卡在"登录中…"）。这里统一兜底。
            if (category == core::FailureCategory::None) {
                m_context.failureCategory = core::FailureCategory::Transient;
            }
            if (m_context.failureDetail.isEmpty()) {
                m_context.failureDetail = _("登录失败，请稍后重试");
            }
            logMessage(m_context.failureDetail, core::LogBus::LevelError);
            // F03/R2-A1：loginMessage 已有 GUI 消费者（内联提示 + 复位 busy），
            // 复用它作为失败结局出口，避免新信号与跨线程元类型注册。
            emit loginMessage(m_context.failureDetail);
        }
    });

    setupFlow();
}

void LoginClient::reportSessionLost()
{
    // E3：这是 ILoginService 上的公开虚入口，调用方可能来自网络线程的任何
    // 失效回包；它同样会清会话、发事实并排状态机动作，必须与其他命令入口
    // 共用线程守卫，不能靠"当前只有谁会调"的口头契约。
    if (!requireNetworkThread("reportSessionLost")) {
        return;
    }
    // 登录态失效意味着接下来会重新登录并换发 JSESSIONID，旧快照作废。
    // F05/R2-M7：清空后必须重建——此前 initLoginCookie 只在启动调用一次，
    // 清空后没有任何路径重建匿名会话，Session 作用域查询会持续失败关闭直到重启。
    http().clearAnonymousSession();
    const bool anonymousQuery =
        configSnapshot()->value(QLatin1String(core::kQueryTicketAnonymousQuery)).toBool();
    http().establishAnonymousSession(anonymousQuery);
    // N36：登录失效即丢弃上一账号的乘车人/令牌，避免重新登录后复用。
    m_session.clearSessionState();
    emit loginStateLost();

    // 能调用本函数的只有保活定时器与下单/候补失效回包，二者都以登录态为前提，
    // 无需再判"是否曾登录过"。排队让当前边动作先落定状态，也避免回调正在跑时
    // 被抢状态机。
    QMetaObject::invokeMethod(this, [this]() {
        if (m_flow.canBeginConf()) {
            advance(LoginFlowEvent::BeginConf);
        }
    }, Qt::QueuedConnection);
}

void LoginClient::setupFlow()
{
    const auto beginConf = [this](LoginContext &context) {
        beginRound(context);
        captureAnonymousSessionIfNeeded();
        requestLoginConf();
        return true;
    };
    const auto beginPassword = [this](LoginContext &context) {
        beginRound(context);
        captureAnonymousSessionIfNeeded();
        context.uam = m_loginConf.isUamLogin();
        requestPasswordStep();
        return true;
    };
    const auto beginSms = [this](LoginContext &context) {
        beginRound(context);
        captureAnonymousSessionIfNeeded();
        context.uam = m_loginConf.isUamLogin();
        context.smsCode = m_pendingSmsCode;
        m_pendingSmsCode.clear();
        requestSmsLogin();
        return true;
    };
    const auto resumeSms = [this](LoginContext &context) {
        context.smsCode = m_pendingSmsCode;
        m_pendingSmsCode.clear();
        requestSmsLogin();
        return true;
    };
    const auto beginQr = [this](LoginContext &context) {
        beginRound(context);
        captureAnonymousSessionIfNeeded();
        requestCreateQrCode();
        emit qrCodeLoadingChanged(true);
        return true;
    };

    for (LoginFlowState from : {LoginIdle, LoginSucceeded, LoginFailed, LoginCancelled}) {
        attach(from, LoginFlowEvent::BeginConf, LoginProbingConf, beginConf);
        attach(from, LoginFlowEvent::BeginPassword, LoginSubmittingPassword, beginPassword);
        attach(from, LoginFlowEvent::BeginSms, LoginSubmittingSms, beginSms);
        attach(from, LoginFlowEvent::BeginQr, LoginFetchingQr, beginQr);
    }
    // 用户切到扫码页时，即使后台自检还在跑也要立刻出二维码。
    attach(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr, beginQr);
    attach(LoginCheckingUam, LoginFlowEvent::BeginQr, LoginFetchingQr, beginQr);

    // 本地端点要求切 UAM：保留本轮配置快照在同一轮里换编码重走前置校验。
    attach(LoginSubmittingPassword, LoginFlowEvent::NeedUam, LoginSubmittingPassword,
           [this](LoginContext &context) {
               // 只改本轮上下文，不写登录方式缓存：UAM 是这次端点要求的结果，
               // 不是用户的持久偏好；写回缓存会让下一次普通登录也走 UAM。
               context.uam = true;
               requestPasswordStep();
               return true;
           });
    attach(LoginSubmittingPassword, LoginFlowEvent::UamPrechecked, LoginSubmittingUam,
           [this](LoginContext &) { requestUamPassword(); return true; });

    const auto needSms = [this](LoginContext &) {
        emit loginStageChanged(core::LoginStage::SmsVerification);
        return true;
    };
    attach(LoginSubmittingPassword, LoginFlowEvent::NeedSms, LoginWaitingSms, needSms);
    attach(LoginSubmittingUam, LoginFlowEvent::NeedSms, LoginWaitingSms, needSms);
    attach(LoginWaitingSms, LoginFlowEvent::SmsRequested, LoginWaitingSms,
           [this](LoginContext &) { requestSmsCode(); return true; });
    attach(LoginWaitingSms, LoginFlowEvent::BeginSms, LoginSubmittingSms, resumeSms);
    // H4：离开短信验证页回 Idle，作废本轮在途短信请求，使密码/扫码入口重新可达。
    attach(LoginWaitingSms, LoginFlowEvent::ExitSms, LoginIdle, [this](LoginContext &context) {
        m_round.invalidate();
        m_pendingSmsCode.clear();
        context.clear();
        emit qrCodeLoadingChanged(false);
        return true;
    });
    attach(LoginSubmittingSms, LoginFlowEvent::ExitSms, LoginIdle, [this](LoginContext &context) {
        m_round.invalidate();
        m_pendingSmsCode.clear();
        context.clear();
        return true;
    });

    // 本地登录成功就是终点；UAM/短信/扫码成功后合流到建立 /otn 会话。
    attach(LoginSubmittingPassword, LoginFlowEvent::Succeeded, LoginSucceeded,
           [this](LoginContext &) { finishLogin(); return true; });
    attach(LoginProbingConf, LoginFlowEvent::Succeeded, LoginSucceeded,
           [this](LoginContext &) {
               // A3：探测确认已登录也是一次 loginConfProbed(true) 事实。
               // 过去只有未登录走 NoSession/SessionLost 边发 false，已登录路径
               // 只发 loginSucceeded，导致等 loginConfProbed 的抢票前置探测永远
               // 等不到 true。SessionFlow 只关心 false（弹登录页），收到 true 无副作用。
               emit loginConfProbed(true);
               finishLogin();
               return true;
           });
    const auto establishSession = [this](LoginContext &) {
        requestWebLogin();
        return true;
    };
    attach(LoginSubmittingUam, LoginFlowEvent::Succeeded, LoginEstablishingSession, establishSession);
    attach(LoginSubmittingSms, LoginFlowEvent::Succeeded, LoginEstablishingSession, establishSession);

    attach(LoginEstablishingSession, LoginFlowEvent::Succeeded, LoginFetchingToken,
           [this](LoginContext &) { requestUamtk(); return true; });
    attach(LoginFetchingToken, LoginFlowEvent::Succeeded, LoginAuthorizingClient,
           [this](LoginContext &context) { requestUamAuthClient(context.apptk); return true; });
    attach(LoginAuthorizingClient, LoginFlowEvent::Succeeded, LoginProbingConf,
           [this](LoginContext &) { requestLoginConf(); return true; });
    attach(LoginCheckingUam, LoginFlowEvent::Succeeded, LoginFetchingToken,
           [this](LoginContext &) { requestUamtk(); return true; });

    attach(LoginProbingConf, LoginFlowEvent::NeedUam, LoginCheckingUam,
           [this](LoginContext &context) {
               context.uam = true;
               requestUamtkStatic();
               return true;
           });
    attach(LoginProbingConf, LoginFlowEvent::NoSession, LoginIdle, [this](LoginContext &) {
        m_keepLoginTimer.stop();
        emit qrCodeLoginAvailable(false);
        // 只有状态机确认未登录才发布探测结果。conf 回包的 is_login=N 对 UAM 用户
        // 只是"要走 uamtk-static"，不能据此弹登录框（否则已登录的 UAM 用户会闪一下）。
        emit loginConfProbed(false);
        return true;
    });
    attach(LoginCheckingUam, LoginFlowEvent::SessionLost, LoginIdle, [this](LoginContext &) {
        // 自检发现未登录是稳定状态，不是"登录态失效"：不发失效通知、不重探 conf。
        // 但要发布探测结果=未登录，启动流程据此弹登录框。
        // 真正的失效通知只来自保活定时器与下单/候补的失效回包（reportSessionLost）。
        m_keepLoginTimer.stop();
        emit qrCodeLoginAvailable(m_loginConf.isSweepLogin());
        emit loginConfProbed(false);
        return true;
    });

    // 扫码：取到码进入轮询态时，由状态机排第一次探测；此后每次回包只发布
    // 事实并派事件，下一次间隔由 ScheduleQrPoll 动作计算。
    attach(LoginFetchingQr, LoginFlowEvent::Succeeded, LoginPollingQr,
           [this](LoginContext &context) { scheduleQrPoll(context); return true; });

    // 扫码：取码退避两段动作分开，定时器回来的是 RetryQr，不会再次排定时器。
    attach(LoginFetchingQr, LoginFlowEvent::ScheduleQrRetry, LoginFetchingQr,
           [this](LoginContext &context) {
               // N18/N30：用成员定时器 + 轮次冻结取代未追踪的 singleShot。
               cancelQrRetry();
               m_qrRetry.set(m_round.value());
               m_qrRetryTimer.start(1000 * context.qrRetry);
               return true;
           });
    attach(LoginFetchingQr, LoginFlowEvent::RetryQr, LoginFetchingQr,
           [this](LoginContext &) { requestCreateQrCode(); return true; });
    attach(LoginPollingQr, LoginFlowEvent::ScheduleQrPoll, LoginPollingQr,
           [this](LoginContext &context) { scheduleQrPoll(context); return true; });
    attach(LoginPollingQr, LoginFlowEvent::CancelQrPoll, LoginPollingQr,
           [this](LoginContext &context) { cancelQrPoll(context); return true; });
    attach(LoginPollingQr, LoginFlowEvent::PollQr, LoginPollingQr,
           [this](LoginContext &context) { requestCheckQrCode(context.qrUuid); return true; });
    attach(LoginPollingQr, LoginFlowEvent::QrConfirmed, LoginEstablishingSession,
           [this](LoginContext &context) {
               cancelQrPoll(context);
               requestWebLogin();
               return true;
           });
    attach(LoginPollingQr, LoginFlowEvent::QrExpired, LoginIdle, [this](LoginContext &context) {
        cancelQrPoll(context);
        emit qrCodeLoadingChanged(false);
        return true;
    });
    attach(LoginPollingQr, LoginFlowEvent::RefreshQr, LoginFetchingQr,
           [this](LoginContext &context) {
               // 用户主动刷新是一次新的取码：停表、作废在途回包、清零退避预算。
               cancelQrPoll(context);
               context.qrRetry = 0;
               context.qrPollBackoff = 0;
               requestCreateQrCode();
               emit qrCodeLoadingChanged(true);
               return true;
           });

    const auto logout = [this](LoginContext &) { requestLogout(); return true; };
    for (LoginFlowState from : {LoginIdle, LoginProbingConf, LoginCheckingUam,
                                LoginSubmittingPassword, LoginSubmittingUam,
                                LoginSubmittingSms, LoginWaitingSms, LoginEstablishingSession,
                                LoginFetchingToken, LoginAuthorizingClient, LoginFetchingQr,
                                LoginPollingQr, LoginSucceeded, LoginFailed, LoginCancelled}) {
        attach(from, LoginFlowEvent::BeginLogout, LoginLoggingOut, logout);
    }
    attach(LoginLoggingOut, LoginFlowEvent::Succeeded, LoginIdle, [this](LoginContext &context) {
        m_keepLoginTimer.stop();
        context.clear();
        // 退出后不保留任何登录方式开关：下一轮必须重新按 login/conf 探测结果判定，
        // 不能把退出前的 isUamLogin 等旧值带进去。
        m_loginConf.reset();
        emit logoutSucceeded();
        return true;
    });
}

void LoginClient::attach(LoginFlowState from, LoginFlowEvent event, LoginFlowState to,
                         const LoginAction &action)
{
    if (!m_flow.setAction(from, event, to, action)) {
        logMessage(_("登录状态机动作注册失败，已拒绝挂接"));
    }
}

bool LoginClient::advance(LoginFlowEvent event)
{
    const DispatchResult result = m_flow.dispatch(event, m_context);
    if (result == DispatchResult::ActionFailedTerminated ||
        result == DispatchResult::ActionFailedNoTerminalEdge) {
        logMessage(_("登录步骤失败，本轮登录已停止"));
    }
    if (result == DispatchResult::Rejected && event != LoginFlowEvent::None &&
        event != LoginFlowEvent::PollQr && event != LoginFlowEvent::ScheduleQrPoll &&
        event != LoginFlowEvent::CancelQrPoll &&
        event != LoginFlowEvent::BeginLogout) {
        const QString eventName = QString::fromLatin1(core::loginflow::loginFlowEventName(event));
        logMessage(_("当前登录状态不接受该步骤，已忽略：state=%1 event=%2")
                       .arg(QString::fromLatin1(core::loginflow::loginFlowStateName(m_flow.state())),
                            eventName));
        // P1-5：拒绝必须发事实，界面据此复位 busy；以前只写日志导致按钮永久"登录中…"。
        emit loginFlowRejected(eventName);
    }
    if (result != DispatchResult::Rejected) {
        emit loginFlowStateChanged(m_flow.state());
    }
    return result != DispatchResult::Rejected;
}

void LoginClient::fail(core::FailureCategory category, const QString &detail)
{
    m_context.failureCategory = category;
    m_context.failureDetail = detail;
    advance(LoginFlowEvent::Failed);
}

void LoginClient::beginRound(LoginContext &context)
{
    // F02：轮次代次自增——此前发出的所有登录步骤回包到此失效，回包到达时
    // 由各自 lambda 按 isStaleRound() 丢弃，无法推进新一轮。
    m_round.invalidate();
    // N18/N30：新一轮必须先停掉上一轮排定的取码退避定时器。
    cancelQrRetry();
    // 新一轮开始前先作废上一轮的扫码轮询：上一轮的定时器与在途回包
    // 都不得落进新轮次的上下文。
    cancelQrPoll(context);
    context.clear();
    // 一轮内所有步骤读同一份配置快照：用户名与新密码不会拼到同一条报文里。
    context.config = configSnapshot();
}

QPair<QString, QString> LoginClient::credentials() const
{
    const net::ProtocolClient::ConfigSnapshot config =
        m_context.config ? m_context.config : configSnapshot();
    const auto &info = config->getUserLoginInfo();
    return qMakePair(info.userName, info.passwd);
}

LoginFlowState LoginClient::loginFlowState() const
{
    return m_flow.state();
}

void LoginClient::initLoginCookie()
{
    if (!requireNetworkThread("initLoginCookie")) {
        return;
    }
    QUrl url = QStringLiteral(INITLOGINCOOKIE);
    http().send(HttpRequest::get(url), [this](QNetworkReply *reply_) { initLoginCookieReply(reply_); });
}

void LoginClient::initLoginCookieReply(QNetworkReply *reply)
{
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        // F04/R2-M8：失败回包不得捕获匿名会话。旧实现忽略状态无条件
        // capture，失败回包 Body 里没有 JSESSIONID 时会擦掉刚刚成功建立的
        // 匿名快照，导致后续 Session 作用域查询持续失败关闭。
        return;
    }
    // /resources/login.html 是匿名会话入口：此刻 Jar 里还没有登录态 Cookie，
    // 快照它的 JSESSIONID。登录成功后 12306 会换发新值覆盖 Jar，但匿名快照
    // 保留下来，供 Session 作用域的余票查询使用。
    http().captureAnonymousSession();
}

void LoginClient::captureAnonymousSessionIfNeeded()
{
    if (http().anonymousSessionId().isEmpty()) {
        http().captureAnonymousSession();
    }
}

bool LoginClient::requireNetworkThread(const char *entry) const
{
    return ProtocolClient::requireNetworkThread(this, entry, "LoginClient");
}

void LoginClient::getLoginConf()
{
    // A6：登录域公开入口统一守卫（经 NetworkExecutor::post 投递后才到达这里）。
    if (!requireNetworkThread("getLoginConf")) {
        return;
    }
    // 状态机在扫码轮询等在途态时 BeginConf 没有出边，advance 会静默拒绝，
    // 请求根本不发、回包永不到达。这里在入口先判守卫：不能进入探测就立即
    // 发布拒绝事实，让启动自检/登录页等探测发起方不必空等。
    if (!m_flow.canBeginConf()) {
        emit loginProbeRejected();
        return;
    }
    advance(LoginFlowEvent::BeginConf);
}

void LoginClient::onLogin()
{
    if (!requireNetworkThread("onLogin")) {
        return;
    }
    const net::ProtocolClient::ConfigSnapshot config = configSnapshot();
    const auto &info = config->getUserLoginInfo();
    if (!core::loginflow::isValidUserName(info.userName) ||
        !core::loginflow::isValidPassword(info.passwd)) {
        emit loginMessage(_("用户名或密码格式不正确，请检查后重试"));
        return;
    }
    advance(LoginFlowEvent::BeginPassword);
}

void LoginClient::onSmsVerificationLogin(const QString &verification_code)
{
    if (!requireNetworkThread("onSmsVerificationLogin")) {
        return;
    }
    m_pendingSmsCode = verification_code;
    advance(LoginFlowEvent::BeginSms);
}

void LoginClient::createQrCode()
{
    if (!requireNetworkThread("createQrCode")) {
        return;
    }
    advance(m_flow.state() == LoginPollingQr ? LoginFlowEvent::RefreshQr
                                             : LoginFlowEvent::BeginQr);
}

void LoginClient::pauseQrPolling()
{
    if (!requireNetworkThread("pauseQrPolling")) {
        return;
    }
    // 视图离开扫码页：只投递意图。状态机决定是否停表、在途回包是否作废。
    advance(LoginFlowEvent::CancelQrPoll);
}

void LoginClient::exitQrPolling()
{
    if (!requireNetworkThread("exitQrPolling")) {
        return;
    }
    // P1-5：用户明确切到密码/短信登录：PollQr 定时器和在途回包由 CancelQrPoll
    // 作废，再用 ExitQr 把状态落回 Idle，使 BeginPassword/BeginSms 入口可达。
    if (m_flow.canExitQr()) {
        advance(LoginFlowEvent::CancelQrPoll);
        advance(LoginFlowEvent::ExitQr);
    }
}

void LoginClient::exitSmsWaiting()
{
    if (!requireNetworkThread("exitSmsWaiting")) {
        return;
    }
    // H4：与 exitQrPolling 对称，用户返回密码登录/关闭登录框时显式退出等待短信态。
    if (m_flow.canExitSms()) {
        advance(LoginFlowEvent::ExitSms);
    } else if (m_flow.state() == LoginIdle) {
        // 已是 Idle：确保 any pending sms code 不残留到下一轮。
        m_pendingSmsCode.clear();
    }
}

void LoginClient::resumeQrPolling()
{
    if (!requireNetworkThread("resumeQrPolling")) {
        return;
    }
    // 视图回到扫码页：若仍在轮询态就按状态机的退避安排下一次探测。
    advance(LoginFlowEvent::ScheduleQrPoll);
}

void LoginClient::scheduleQrPoll(LoginContext &context)
{
    // 已经在等一次回包时不重复排期：每个 PollQr 只对应一个在途请求。
    if (m_qrPollTimer.isActive()) {
        return;
    }
    m_qrPollTimer.start(core::loginflow::qrPollDelayMs(context.qrPollBackoff));
}

void LoginClient::cancelQrRetry()
{
    m_qrRetryTimer.stop();
}

void LoginClient::cancelQrPoll(LoginContext &)
{
    m_qrPollTimer.stop();
    cancelQrRetry();
    // 作废这一代：已经发出的 checkqr 回包到达时会被当作迟到回包丢弃。
    m_qrPoll.invalidate();
}

void LoginClient::sendSmsRequest(const QString &idCardNumTail)
{
    if (!requireNetworkThread("sendSmsRequest")) {
        return;
    }
    m_context.smsIdCardTail = idCardNumTail;
    // B4：只有状态机接了 SmsRequested（当前态确有出边，请求已发）才发布
    // 接受事实；非法状态由 advance() 发 loginFlowRejected，界面不启动倒计时。
    if (advance(LoginFlowEvent::SmsRequested)) {
        emit smsRequestAccepted();
    }
}

void LoginClient::logout()
{
    if (!requireNetworkThread("logout")) {
        return;
    }
    // F02：登出即作废所有在途登录步骤回包，避免旧回包在登出过程中把状态机
    // 推回登录态。登出自己的回包不走 round serial（它是收尾流程）。
    m_round.invalidate();
    // N18/N30：注销立即停掉取码退避，避免陈旧 RetryQr 在新会话里触发建码。
    cancelQrRetry();
    // N28/N36：注销即丢弃上一账号的共享会话数据（乘车人/令牌）。
    m_session.clearSessionState();
    advance(LoginFlowEvent::BeginLogout);
}

void LoginClient::requestLoginConf()
{
    ReqParam param;
    QUrl url = QStringLiteral(LOGINCONFURL);
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        getLoginConfReply(reply_);
    });
}

void LoginClient::requestUamtkStatic()
{
    ReqParam data;
    QUrl url(QStringLiteral(PASSPORT_APPTK_STATIC));
    data.put(_("appid"), _(PASSPORT_APPID));
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, data), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        uamtkStaticReply(reply_);
    });
}

void LoginClient::requestPasswordStep()
{
    const QPair<QString, QString> cred = credentials();
    const quint64 serial = m_round.value();
    if (m_context.uam) {
        ReqParam param;
        param.put(_("username"), cred.first);
        param.put(_("appid"), _(PASSPORT_APPID));
        QUrl url(QStringLiteral(CHECK_LOGIN_PASSPORT_URL));
        http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
            if (isStaleRound(serial)) { return; }
            passwordPrecheckReply(reply_);
        });
        return;
    }
    ReqParam param;
    core::loginflow::fillLocalLoginParams(param, cred.first, cred.second);
    QUrl url = QStringLiteral(LOGINAYSNSUGGEST);
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        localLoginReply(reply_);
    });
}

void LoginClient::requestUamPassword()
{
    const QPair<QString, QString> cred = credentials();
    ReqParam param;
    core::loginflow::fillUamLoginParams(param, cred.first, cred.second);
    QList<std::pair<QString, QString>> headers;
    headers.push_back(std::pair("isPasswordCopy", QLatin1String("")));
    headers.push_back(std::pair("appFlag", QLatin1String("")));
    QUrl url = QStringLiteral(PASSPORT_LOGIN);
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, param, headers), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        uamPasswordReply(reply_);
    });
}

void LoginClient::requestSmsLogin()
{
    const QPair<QString, QString> cred = credentials();
    ReqParam param;
    core::loginflow::fillSmsLoginParams(param, cred.first, cred.second,
                                        m_context.smsCode);
    const quint64 serial = m_round.value();
    if (m_context.uam) {
        QList<std::pair<QString, QString>> headers;
        headers.push_back(std::pair("isPasswordCopy", QLatin1String("")));
        headers.push_back(std::pair("appFlag", QLatin1String("")));
        QUrl url(QStringLiteral(PASSPORT_LOGIN));
        http().send(HttpRequest::post(url, param, headers), [this, serial](QNetworkReply *reply_) {
            if (isStaleRound(serial)) { return; }
            smsLoginReply(reply_);
        });
        return;
    }
    QUrl url = QStringLiteral(LOGINAYSNSUGGEST);
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        smsLoginReply(reply_);
    });
}

void LoginClient::requestSmsCode()
{
    ReqParam param;
    param.put(_("appid"), _(PASSPORT_APPID));
    param.put(_("username"), credentials().first);
    param.put(_("castNum"), m_context.smsIdCardTail);
    QUrl url = QStringLiteral(SMS_VERIFICATION);
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        smsSendReply(reply_);
    });
}

void LoginClient::requestWebLogin()
{
    ReqParam param;
    core::loginflow::fillWebLoginParams(param);
    QUrl url(QStringLiteral(USERLOGIN));
    const quint64 serial = m_round.value();
    // JS 用 POST 表单（_json_att）而不是 GET 来建立 /otn 会话。
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        webLoginReply(reply_);
    });
}

void LoginClient::requestUamtk()
{
    QUrl url(QStringLiteral(PASSPORT_UAMTK));
    ReqParam param;
    param.put(_("appid"), _(PASSPORT_APPID));
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        uamtkReply(reply_);
    });
}

void LoginClient::requestUamAuthClient(const QString &apptk)
{
    QUrl url(_(UAMAUTHCLIENT));
    ReqParam param;
    param.put(_("tk"), apptk);
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) { return; }
        uamAuthClientReply(reply_);
    });
}

void LoginClient::requestCreateQrCode()
{
    ReqParam data;
    QUrl url = QStringLiteral(QR64);
    data.put(_("appid"), _(PASSPORT_APPID));
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, data), [this, serial](QNetworkReply *reply_) {
        // R2-P1-09：仅轮次校验不够——从 LoginFetchingQr 经 ExitQr 回 Idle 时
        // m_round 代次 不变，在途取码回包仍会通过并推进 Idle 状态机。补状态守卫：
        // 只有仍在取码态的回包才处理，离开取码态后一律丢弃。
        if (isStaleRound(serial) || m_flow.state() != LoginFetchingQr) { return; }
        qrFetchReply(reply_);
    });
}

void LoginClient::requestCheckQrCode(const QString &uuid)
{
    QUrl url = QStringLiteral(CHECKQR);
    ReqParam param;
    param.put(_("RAIL_DEVICEID"), QLatin1String(""));
    param.put(("RAIL_EXPIRATION"), QLatin1String(""));
    param.put(_("uuid"), uuid);
    param.put(_("appid"), _(PASSPORT_APPID));
    // 代次随请求冻结：暂停/刷新/离开扫码态后到的旧回包一律丢弃，
    // 不会重排定时器，也不会推进已经离开的扫码状态。
    const quint64 serial = m_qrPoll.begin();
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (!m_qrPoll.isCurrent(serial) || m_flow.state() != LoginPollingQr) {
            return;
        }
        qrCheckReply(reply_);
    });
}

void LoginClient::requestLogout()
{
    QUrl url(_(LOGOUT));
    http().send(HttpRequest::get(url), [this](QNetworkReply *reply_) { logoutReply(reply_); });
}

void LoginClient::finishLogin()
{
    // 登录成功在运行日志留痕。只走日志总线（logMessage），不经 loginMessage——
    // 后者在 GUI 侧是弹窗出口，成功不该弹窗（见 check_login_flow.py）。
    logMessage(_("已登录"));
    emit loginSucceeded();
    initMy12306Api();
    if (!m_keepLoginTimer.isActive()) {
        m_keepLoginTimer.start();
    }
    // 登录成功后的拉乘车人、取公网 IP、初始化余票由组合根接线触发。
}

void LoginClient::keepLogin()
{
    initMy12306Api();
}

void LoginClient::initMy12306Api()
{
    QUrl url = QStringLiteral(INITMY12306API);
    ReqParam param;
    // R2-P2-10：保活回包绑定发起时的登录轮次。logout/新一轮会递增
    // m_round 代次，旧账号的迟到保活回包不得再 reportSessionLost 清空新会话。
    const quint64 serial = m_round.value();
    http().send(HttpRequest::post(url, param), [this, serial](QNetworkReply *reply_) {
        if (isStaleRound(serial)) {
            return;
        }
        initMy12306ApiReply(reply_);
    });
}

// 回包函数只做两件事：发布事实、派事件。下一步请求一律由状态机边动作发出。

void LoginClient::getLoginConfReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    if (!replyCheck.isOk()) {
        m_loginConf.reset();
        if (m_flow.state() == LoginProbingConf) {
            // F29：探测失败不是"未登录"。发布独立的失败事实，并把状态机收进
            // Failed 终态，避免在途状态滞留后迟到回包再次改结论。
            emit loginProbeFailed(core::FeedbackMessage{
                _("登录状态探测失败：%1").arg(replyCheck.detail),
                core::FeedbackSeverity::Error, true});
            advance(LoginFlowEvent::Failed);
        }
        return;
    }

    const QVariantMap dataMap = response[_("data")].toMap();
    if (dataMap.isEmpty()) {
        // 没有 data 就不能拿上一次的 isLogin 冒充本次结论；旧开关也必须清掉。
        m_loginConf.reset();
        if (m_flow.state() == LoginProbingConf) {
            // F29：同 HTTP 错误，空数据也只是"探测没拿到结论"，不是未登录。
            emit loginProbeFailed(core::FeedbackMessage{
                _("登录状态探测失败：服务端未返回登录信息"),
                core::FeedbackSeverity::Error, true});
            advance(LoginFlowEvent::Failed);
        }
        return;
    }
    {
        const QString messagePasscode = dataMap[_("is_message_passCode")].toString();
        m_loginConf.setFromLoginConfReply(
            dataMap[_("is_uam_login")].toString() == _("Y"),
            dataMap[_("is_login_passCode")].toString() == _("Y"),
            dataMap[_("is_sweep_login")].toString() == _("Y"),
            dataMap[_("is_login")].toString() == _("Y"),
            messagePasscode.isEmpty() || messagePasscode == _("Y"));
        const QString queryUrl = dataMap[_("queryUrl")].toString();
        if (!queryUrl.isEmpty()) {
            m_state.setLeftTicketUrl(_(BASEURL PUBLICNAME) + '/' + queryUrl);
        }
    }
    // 用户切到扫码页抢占了自检时，配置已经刷新，但迟到回包不能再推进流程。
    // 这里不发布探测结果：is_login=N 对 UAM 用户不是"未登录"，要走完
    // uamtk-static 才知道；结论由 NoSession / SessionLost 两条边统一发布。
    if (m_flow.state() == LoginProbingConf) {
        advance(eventOf(judgeLoginConfReply(true, m_loginConf.isLogin(),
                                            m_loginConf.isUamLogin())));
    }
}

void LoginClient::passwordPrecheckReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const int resultCode = response[_("result_code")].toInt();
    const int loginCheckCode = response[_("login_check_code")].toInt();
    const LoginVerdict verdict = judgePasswordPrecheckReply(replyCheck.isOk(), resultCode,
                                                            loginCheckCode);
    if (verdict == LoginVerdict::Failed) {
        m_context.failureCategory = core::FailureCategory::BusinessRejected;
        m_context.failureDetail = response[_("result_message")].toString();
        // 1/2 需要滑块/图形验证后才提交密码；滑块子系统尚未接入，
        // 明确告知用户而非伪造登录成功（N26 修复前正是这里把 0/1/2 当成功）。
        if (m_context.failureDetail.isEmpty() &&
            (loginCheckCode == 1 || loginCheckCode == 2)) {
            m_context.failureDetail = _("该账号需要先完成滑块/图形验证，请在网页登录后重试");
        } else {
            emit loginCredentialsRejected();
        }
    }
    advance(eventOf(verdict));
}

void LoginClient::uamtkStaticReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const int resultCode = response[_("result_code")].toInt();
    const LoginVerdict verdict = judgeUamtkStaticReply(replyCheck.isOk(), resultCode);
    if (verdict == LoginVerdict::SessionLost || verdict == LoginVerdict::Failed) {
        m_context.failureCategory = core::FailureCategory::SessionExpired;
        m_context.failureDetail = response[_("result_message")].toString();
    }
    // 与 conf 一样：被扫码抢占后，这份自检结果只保留在配置里，不再派事件。
    if (m_flow.state() == LoginCheckingUam) {
        advance(eventOf(verdict));
    }
}

void LoginClient::localLoginReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const core::loginflow::LocalLoginReply outcome =
        core::loginflow::parseLocalLoginReply(response);
    const LoginVerdict verdict =
        replyCheck.isOk() ? judgeLocalLoginReply(outcome) : LoginVerdict::Failed;
    // 登录成功不再弹窗：成功事实由 loginSucceeded 与状态栏"已登陆"表达。
    // otherMsg / notice 是失败或需要统一认证的提示，只在非成功分支发布；
    // 界面把 loginMessage 弹成 QMessageBox，成功路径发出去就会挡住主界面。
    if (verdict != LoginVerdict::Proceed) {
        if (!outcome.otherMessage.isEmpty()) {
            emit loginMessage(outcome.otherMessage);
        }
        if (!outcome.notice.isEmpty()) {
            emit loginMessage(outcome.notice);
        }
    }
    if (verdict == LoginVerdict::Failed && outcome.notice.isEmpty()) {
        m_context.failureCategory = core::FailureCategory::BusinessRejected;
        m_context.failureDetail = _("登录失败，请检查账号密码或验证码");
        emit loginCredentialsRejected();
    }
    advance(eventOf(verdict));
}

void LoginClient::uamPasswordReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const int resultCode = response[_("result_code")].toInt();
    const QString message = response[_("result_message")].toString();
    const LoginVerdict verdict = judgeUamPasswordReply(replyCheck.isOk(), resultCode);
    // 登录成功不弹窗：101（密码过久未改）与其它待处理码都不是 Proceed，
    // 仍在守卫内发布提示；result_code=0 的成功回包一律不占 loginMessage。
    // N31/N62：Failed 文案交给终态钩子统一发，避免与 failureDetail 重复弹窗。
    if (verdict != LoginVerdict::Proceed) {
        if (verdict == LoginVerdict::Failed) {
            // 终态钩子是失败事实的唯一出口，这里不再发 loginMessage。
        } else if (resultCode == 101) {
            emit loginMessage(_("您的密码很久没有修改了，为降低安全风险，请重新设置密码后再登录"));
        } else if (!message.isEmpty()) {
            emit loginMessage(message);
        }
    }
    if (message.startsWith(_("用户名或密码错误"))) {
        emit loginStageChanged(core::LoginStage::UserNamePassword);
    }
    if (verdict == LoginVerdict::Failed) {
        m_context.failureCategory = core::FailureCategory::BusinessRejected;
        m_context.failureDetail = message;
        if (message.startsWith(_("用户名或密码错误"))) {
            emit loginCredentialsRejected();
        }
    }
    advance(eventOf(verdict));
}

void LoginClient::smsLoginReply(QNetworkReply *reply)
{
    if (!m_context.uam) {
        localLoginReply(reply);
        return;
    }
    uamPasswordReply(reply);
}

void LoginClient::webLoginReply(QNetworkReply *reply)
{
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        // N31/N62：网络失败也要有终态事实，终态钩子据此复位 busy + 提示。
        m_context.failureCategory = replyCheck.category != core::FailureCategory::None
            ? replyCheck.category : core::FailureCategory::Transient;
        m_context.failureDetail = replyCheck.detail.isEmpty()
            ? _("统一认证登录失败，请稍后重试") : replyCheck.detail;
    }
    advance(eventOf(judgeWebLoginReply(replyCheck.isOk())));
}

void LoginClient::uamtkReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const int resultCode = response[_("result_code")].toInt();
    const QString apptk = response[_("newapptk")].toString();
    const QString message = response[_("result_message")].toString();
    if (replyCheck.isOk() && resultCode == 0 && !apptk.isEmpty()) {
        m_session.setApptk(apptk);
        m_context.apptk = apptk;
    }
    // N31/N62：失败文案由终态钩子统一发（见 failureDetail），这里不再直接
    // emit loginMessage，否则错误回包会顺序弹出两次模态框。
    const LoginVerdict verdict = judgeUamtkReply(replyCheck.isOk(), resultCode, !apptk.isEmpty());
    if (verdict == LoginVerdict::Failed) {
        m_context.failureCategory = core::FailureCategory::SessionExpired;
        m_context.failureDetail = message;
    }
    advance(eventOf(verdict));
}

void LoginClient::uamAuthClientReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const int resultCode = response[_("result_code")].toInt();
    const QString message = response[_("result_message")].toString();
    // N31/N62：失败文案由终态钩子统一发，避免重复弹窗（见 failureDetail）。
    const LoginVerdict verdict = judgeClientAuthReply(replyCheck.isOk(), resultCode);
    if (verdict == LoginVerdict::Failed) {
        m_context.failureCategory = core::FailureCategory::SessionExpired;
        m_context.failureDetail = message;
    }
    advance(eventOf(verdict));
}

void LoginClient::qrFetchReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const int resultCode = response[_("result_code")].toInt();
    if (replyCheck.isOk() && resultCode == 0) {
        const core::QrCodePayload payload = core::QrCodePayload::parse(response);
        // 这一次取码成功，排定的退避重试已无必要，先停表（N18/N30）。
        cancelQrRetry();
        // 轮询标识必须来自这一次取码回包：空 uuid 的 checkqr 会被服务端
        // 当成已失效，界面刚显示二维码就跳“二维码已失效”。
        m_context.qrUuid = payload.uuid;
        m_context.qrRetry = 0;
        emit qrCodeLoadingChanged(false);
        emit qrCodeReceived(payload);
        advance(eventOf(judgeQrFetchReply(true, 0, false, 0, kMaxQrCodeRetries)));
        return;
    }

    ++m_context.qrRetry;
    const LoginVerdict verdict = judgeQrFetchReply(replyCheck.isOk(), resultCode,
                                                   retriableQrError(reply), m_context.qrRetry,
                                                   kMaxQrCodeRetries);
    if (verdict == LoginVerdict::Failed) {
        m_context.failureCategory = core::FailureCategory::Transient;
        m_context.failureDetail = _("获取登录二维码失败，请稍后再试");
        emit qrCodeLoadingChanged(false);
    }
    advance(eventOf(verdict));
}

void LoginClient::qrCheckReply(QNetworkReply *reply)
{
    // checkqr 的状态码在 result_code（字符串 "0"/"1"/"2"/"3"），没有 status 字段。
    // 这里只让传输层检查依赖 HTTP/网络状态；正文按 JSON 宽容解析，不依赖
    // Content-Type。之前的通用 JSON 入口会因偶发非 JSON Content-Type 把整包判失败，
    // 把瞬态的 status=1 吞掉：界面不显示"已扫码"，用户不确认，二维码随后自然过期。
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    int qrStatus = 0;
    bool qrStatusParsed = false;
    if (replyCheck.isOk()) {
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &parseError);
        if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
            const QJsonObject top = doc.object();
            if (top.contains(_("result_code"))) {
                qrStatus = top.value(_("result_code")).toVariant().toInt();
                qrStatusParsed = true;
            }
        }
    }

    // 界面提示与状态机判定必须用同一个码，否则"已扫码/已确认"既显示不出来也不推进流程。
    const bool replyOk = replyCheck.isOk() && qrStatusParsed;
    if (replyOk) {
        emit qrCodeStatusChanged(qrStatus);
        // 状态有进展（待扫→已扫）就重置退避，回到 1s 节奏；无变化才累加。
        if (qrStatus != m_context.lastQrStatus) {
            m_context.lastQrStatus = qrStatus;
            m_context.qrPollBackoff = 0;
        }
    }

    const LoginVerdict verdict = judgeQrCheckReply(replyOk, qrStatus);
    if (verdict == LoginVerdict::PollAgain) {
        ++m_context.qrPollBackoff;
    }
    advance(eventOf(verdict));
}

void LoginClient::smsSendReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    const int resultCode = response[_("result_code")].toInt();
    const QString serverMessage = response[_("result_message")].toString();
    const bool success = replyCheck.isOk() && (resultCode == 0 || resultCode == 6 || resultCode == 11);
    // M24：倒计时只能由服务端确认成功后的事实启动；失败必须给出原因并复位按钮。
    if (success) {
        if (!serverMessage.isEmpty()) {
            emit loginReminderChanged(serverMessage);
        }
        emit smsSendFinished(true, serverMessage);
    } else {
        const QString reason = !serverMessage.isEmpty() ? serverMessage
            : (!replyCheck.detail.isEmpty() ? replyCheck.detail : _("获取验证码失败，请稍后重试"));
        logMessage(reason, core::LogBus::LevelError);
        emit smsSendFinished(false, reason);
    }
}

void LoginClient::logoutReply(QNetworkReply *reply)
{
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        // N31/N62：登出失败也是终态事实，终态钩子据此复位 busy + 提示。
        m_context.failureCategory = replyCheck.category != core::FailureCategory::None
            ? replyCheck.category : core::FailureCategory::Transient;
        m_context.failureDetail = replyCheck.detail.isEmpty()
            ? _("注销失败，请稍后重试") : replyCheck.detail;
    }
    advance(eventOf(judgeLogoutReply(replyCheck.isOk())));
}

void LoginClient::initMy12306ApiReply(QNetworkReply *reply)
{
    QVariantMap response;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);
    if (!replyCheck.isOk()) {
        const QByteArray body = response[_("data")].toByteArray();
        if (body.contains("/otn/login/init")) {
            logMessage(_("当前登陆状态已失效，需要重新登陆"));
            // 保活发现的是真失效：发布失效事实并重探 conf（重探走排队，
            // 不在回包里直接派 BeginConf 打断正在跑的登录流程）。
            reportSessionLost();
        }
    }
}
