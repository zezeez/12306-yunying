#include "core/login/login_fsm.h"

namespace core::loginflow {

LoginVerdict judgeLocalLoginReply(const LocalLoginReply &reply)
{
    if (!reply.accepted) {
        return LoginVerdict::Failed;
    }
    if (reply.loginOk) {
        return LoginVerdict::Proceed;
    }
    // JS 收到 uamflag=1 会 reload 后重走统一认证；这里保留同一事实。
    if (reply.uamRequired) {
        return LoginVerdict::NeedUam;
    }
    // 有明确提示时回包函数会把它发给界面；流程本身到此结束，不能停在半途。
    return LoginVerdict::Failed;
}

LoginVerdict judgePasswordPrecheckReply(bool replyOk, int resultCode, int loginCheckCode)
{
    if (!replyOk || resultCode != 0) {
        return LoginVerdict::Failed;
    }
    switch (loginCheckCode) {
    case 0:
        // 前置校验通过 ≠ 已登录：必须去提交 web/login（N26）。
        return LoginVerdict::UamPrechecked;
    case 1:
    case 2:
        // JS 在这两个码要先过滑块/图形验证才会提交密码，且都不算成功。
        // 滑块子系统落地前先明确拒绝，绝不复用"前置即成功"的错误路径。
        return LoginVerdict::Failed;
    case 3:
        return LoginVerdict::NeedSms;
    default:
        return LoginVerdict::Failed;
    }
}

LoginVerdict judgeUamPasswordReply(bool replyOk, int resultCode)
{
    if (!replyOk) {
        return LoginVerdict::Failed;
    }
    // 101 是「密码很久没改」的提示，91/92/94/95/97 由回包函数发布文案；
    // 都不是「这一步成功」，但也不是需要收尾的失败。
    switch (resultCode) {
    case 0:
        return LoginVerdict::Proceed;
    case 91:
    case 92:
    case 94:
    case 95:
    case 97:
    case 101:
        return LoginVerdict::Ignore;
    default:
        return LoginVerdict::Failed;
    }
}

LoginVerdict judgeWebLoginReply(bool replyOk)
{
    return replyOk ? LoginVerdict::Proceed : LoginVerdict::Failed;
}

LoginVerdict judgeUamtkReply(bool replyOk, int resultCode, bool hasApptk)
{
    if (!replyOk || resultCode != 0 || !hasApptk) {
        return LoginVerdict::Failed;
    }
    return LoginVerdict::Proceed;
}

LoginVerdict judgeClientAuthReply(bool replyOk, int resultCode)
{
    if (!replyOk || resultCode != 0) {
        return LoginVerdict::Failed;
    }
    return LoginVerdict::Proceed;
}

LoginVerdict judgeLoginConfReply(bool replyOk, bool isLogin, bool isUamLogin)
{
    if (!replyOk) {
        return LoginVerdict::Failed;
    }
    if (isLogin) {
        return LoginVerdict::Proceed;
    }
    return isUamLogin ? LoginVerdict::NeedUam : LoginVerdict::NoSession;
}

LoginVerdict judgeUamtkStaticReply(bool replyOk, int resultCode)
{
    if (!replyOk) {
        return LoginVerdict::Failed;
    }
    return resultCode == 0 ? LoginVerdict::Proceed : LoginVerdict::SessionLost;
}

LoginVerdict judgeQrFetchReply(bool replyOk, int resultCode, bool retriableError,
                               int retry, int maxRetries)
{
    if (replyOk && resultCode == 0) {
        return LoginVerdict::Proceed;
    }
    // 断网/超时之外的错误立刻收尾；其余按 1s、2s、3s 退避，避免请求风暴。
    if (!replyOk && retriableError && retry <= maxRetries) {
        return LoginVerdict::Retry;
    }
    return LoginVerdict::Failed;
}

LoginVerdict judgeQrCheckReply(bool replyOk, int qrStatus)
{
    // 12306 的 checkqr 把二维码状态放在 result_code（字符串 "0"/"1"/"2"/"3"），
    // 没有独立的 status 字段：0 待扫码、1 已扫码未确认、2 已确认、3/5 失效。
    // 调用方传进来的就是 result_code 转出的状态；这里不能要求它为 0，
    // 否则"已扫码=1/已确认=2"会被当成非业务成功码忽略，扫码彻底失效。
    // 瞬时网络错误不是终态：交回状态机按退避再排一次，节奏不依赖 UI 定时器。
    if (!replyOk) {
        return LoginVerdict::PollAgain;
    }
    switch (qrStatus) {
    case 2:
        return LoginVerdict::QrConfirmed;
    case 3:
    case 5:
        return LoginVerdict::QrExpired;
    default:
        // 0 待扫 / 1 已扫未授权：继续轮询，不在这里决定间隔。
        return LoginVerdict::PollAgain;
    }
}

int qrPollDelayMs(int backoff)
{
    const int step = backoff < 0 ? 0 : backoff;
    // 1s 起步，每多一次无变化加 1s，5s 封顶；状态一变调用方清零回到 1s。
    const int seconds = step < 4 ? step + 1 : 5;
    return seconds * 1000;
}

LoginVerdict judgeLogoutReply(bool replyOk)
{
    return replyOk ? LoginVerdict::Proceed : LoginVerdict::Failed;
}

LoginFlowEvent eventOf(LoginVerdict verdict)
{
    switch (verdict) {
    case LoginVerdict::Proceed:     return LoginFlowEvent::Succeeded;
    case LoginVerdict::PollAgain:   return LoginFlowEvent::ScheduleQrPoll;
    case LoginVerdict::NeedUam:     return LoginFlowEvent::NeedUam;
    case LoginVerdict::UamPrechecked: return LoginFlowEvent::UamPrechecked;
    case LoginVerdict::NeedSms:     return LoginFlowEvent::NeedSms;
    case LoginVerdict::NoSession:   return LoginFlowEvent::NoSession;
    case LoginVerdict::SessionLost: return LoginFlowEvent::SessionLost;
    case LoginVerdict::QrConfirmed: return LoginFlowEvent::QrConfirmed;
    case LoginVerdict::QrExpired:   return LoginFlowEvent::QrExpired;
    case LoginVerdict::Retry:       return LoginFlowEvent::ScheduleQrRetry;
    case LoginVerdict::Ignore:      return LoginFlowEvent::None;
    case LoginVerdict::Failed:      return LoginFlowEvent::Failed;
    }
    return LoginFlowEvent::None;
}

const char *loginFlowEventName(LoginFlowEvent event)
{
    switch (event) {
    case LoginFlowEvent::None:           return "None";
    case LoginFlowEvent::BeginConf:      return "BeginConf";
    case LoginFlowEvent::BeginPassword:  return "BeginPassword";
    case LoginFlowEvent::BeginSms:       return "BeginSms";
    case LoginFlowEvent::SmsRequested:   return "SmsRequested";
    case LoginFlowEvent::BeginQr:        return "BeginQr";
    case LoginFlowEvent::RefreshQr:      return "RefreshQr";
    case LoginFlowEvent::RetryQr:        return "RetryQr";
    case LoginFlowEvent::ScheduleQrRetry:return "ScheduleQrRetry";
    case LoginFlowEvent::ScheduleQrPoll: return "ScheduleQrPoll";
    case LoginFlowEvent::CancelQrPoll:   return "CancelQrPoll";
    case LoginFlowEvent::ExitQr:         return "ExitQr";
    case LoginFlowEvent::ExitSms:        return "ExitSms";
    case LoginFlowEvent::PollQr:         return "PollQr";
    case LoginFlowEvent::Succeeded:      return "Succeeded";
    case LoginFlowEvent::UamPrechecked:  return "UamPrechecked";
    case LoginFlowEvent::NeedUam:        return "NeedUam";
    case LoginFlowEvent::NeedSms:        return "NeedSms";
    case LoginFlowEvent::QrConfirmed:    return "QrConfirmed";
    case LoginFlowEvent::QrExpired:      return "QrExpired";
    case LoginFlowEvent::NoSession:      return "NoSession";
    case LoginFlowEvent::SessionLost:    return "SessionLost";
    case LoginFlowEvent::BeginLogout:    return "BeginLogout";
    case LoginFlowEvent::Failed:         return "Failed";
    }
    return "Unknown";
}

const char *loginFlowStateName(LoginFlowState state)
{
    switch (state) {
    case LoginIdle:               return "LoginIdle";
    case LoginProbingConf:        return "LoginProbingConf";
    case LoginCheckingUam:        return "LoginCheckingUam";
    case LoginSubmittingPassword: return "LoginSubmittingPassword";
    case LoginSubmittingUam:      return "LoginSubmittingUam";
    case LoginSubmittingSms:      return "LoginSubmittingSms";
    case LoginWaitingSms:         return "LoginWaitingSms";
    case LoginEstablishingSession:return "LoginEstablishingSession";
    case LoginFetchingToken:      return "LoginFetchingToken";
    case LoginAuthorizingClient:  return "LoginAuthorizingClient";
    case LoginFetchingQr:         return "LoginFetchingQr";
    case LoginPollingQr:          return "LoginPollingQr";
    case LoginLoggingOut:         return "LoginLoggingOut";
    case LoginSucceeded:          return "LoginSucceeded";
    case LoginFailed:             return "LoginFailed";
    case LoginCancelled:          return "LoginCancelled";
    }
    return "Unknown";
}

namespace {

core::orderflow::FlowPolicy<LoginFlowState, LoginFlowEvent> loginPolicy()
{
    core::orderflow::FlowPolicy<LoginFlowState, LoginFlowEvent> policy;
    policy.domain = QStringLiteral("login");
    policy.idleState = LoginIdle;
    policy.succeededState = LoginSucceeded;
    policy.failedState = LoginFailed;
    policy.cancelledState = LoginCancelled;
    policy.noneEvent = LoginFlowEvent::None;
    policy.failedEvent = LoginFlowEvent::Failed;
    policy.beginEvent = LoginFlowEvent::BeginPassword;
    policy.retryEvent = LoginFlowEvent::RetryQr;
    policy.entryEvents = {LoginFlowEvent::BeginConf, LoginFlowEvent::BeginPassword,
                          LoginFlowEvent::BeginSms, LoginFlowEvent::BeginQr,
                          LoginFlowEvent::BeginLogout};
    return policy;
}

} // namespace

LoginFlow::LoginFlow()
    : FlowMachine<LoginFlowState, LoginFlowEvent, LoginContext>(loginPolicy())
{
    const LoginFlowState states[] = {
        LoginIdle, LoginProbingConf, LoginCheckingUam, LoginSubmittingPassword,
        LoginSubmittingUam, LoginSubmittingSms, LoginWaitingSms,
        LoginEstablishingSession, LoginFetchingToken, LoginAuthorizingClient,
        LoginFetchingQr, LoginPollingQr, LoginLoggingOut,
        LoginSucceeded, LoginFailed, LoginCancelled
    };

    // 活动态都要有失败出边：动作返回 false 时由机器统一落到终态并收尾。
    // 成功态没有失败边，避免登录成功后的迟到回包把状态翻回失败。
    for (LoginFlowState state : states) {
        if (state != LoginSucceeded && state != LoginFailed && state != LoginCancelled) {
            addTransition(state, LoginFlowEvent::Failed, LoginFailed);
        }
        if (state != LoginLoggingOut) {
            addTransition(state, LoginFlowEvent::BeginLogout, LoginLoggingOut);
        }
    }

    // 四个入口和三个终态：终态可以开新一轮，入口动作会先清掉上一轮暂存。
    for (LoginFlowState from : {LoginIdle, LoginSucceeded, LoginFailed, LoginCancelled}) {
        addTransition(from, LoginFlowEvent::BeginConf, LoginProbingConf);
        addTransition(from, LoginFlowEvent::BeginPassword, LoginSubmittingPassword);
        addTransition(from, LoginFlowEvent::BeginSms, LoginSubmittingSms);
        addTransition(from, LoginFlowEvent::BeginQr, LoginFetchingQr);
    }

    addTransition(LoginProbingConf, LoginFlowEvent::Succeeded, LoginSucceeded);
    addTransition(LoginProbingConf, LoginFlowEvent::NeedUam, LoginCheckingUam);
    addTransition(LoginProbingConf, LoginFlowEvent::NoSession, LoginIdle);
    // conf / uamtk-static 是后台自检，不是用户发起的登录步骤：用户切到扫码页
    // 时允许直接抢占，迟到的自检回包由回包函数按状态隔离，不再推进流程。
    addTransition(LoginProbingConf, LoginFlowEvent::BeginQr, LoginFetchingQr);
    addTransition(LoginCheckingUam, LoginFlowEvent::BeginQr, LoginFetchingQr);

    addTransition(LoginCheckingUam, LoginFlowEvent::Succeeded, LoginFetchingToken);
    addTransition(LoginCheckingUam, LoginFlowEvent::SessionLost, LoginIdle);

    // 本地成功直接收尾；UAM 前置校验通过后进入统一认证提交。
    addTransition(LoginSubmittingPassword, LoginFlowEvent::Succeeded, LoginSucceeded);
    addTransition(LoginSubmittingPassword, LoginFlowEvent::UamPrechecked, LoginSubmittingUam);
    addTransition(LoginSubmittingPassword, LoginFlowEvent::NeedSms, LoginWaitingSms);
    // 本地端点要求切 UAM：同一轮内换编码重走前置校验，不另起一轮。
    addTransition(LoginSubmittingPassword, LoginFlowEvent::NeedUam, LoginSubmittingPassword);

    addTransition(LoginSubmittingUam, LoginFlowEvent::Succeeded, LoginEstablishingSession);
    addTransition(LoginSubmittingUam, LoginFlowEvent::NeedSms, LoginWaitingSms);
    addTransition(LoginSubmittingSms, LoginFlowEvent::Succeeded, LoginEstablishingSession);
    addTransition(LoginWaitingSms, LoginFlowEvent::SmsRequested, LoginWaitingSms);
    addTransition(LoginWaitingSms, LoginFlowEvent::BeginSms, LoginSubmittingSms);
    // H4：用户从短信页返回密码登录/关闭登录框时退出等待短信态回 Idle，
    // 否则 BeginPassword/BeginQr 在 WaitingSms 态无出边，本会话无法再登录。
    addTransition(LoginWaitingSms, LoginFlowEvent::ExitSms, LoginIdle);
    addTransition(LoginSubmittingSms, LoginFlowEvent::ExitSms, LoginIdle);

    // 三条提交链路在「建 /otn 会话」合流，后半段只有一条路径。
    addTransition(LoginEstablishingSession, LoginFlowEvent::Succeeded, LoginFetchingToken);
    addTransition(LoginFetchingToken, LoginFlowEvent::Succeeded, LoginAuthorizingClient);
    addTransition(LoginAuthorizingClient, LoginFlowEvent::Succeeded, LoginProbingConf);

    addTransition(LoginFetchingQr, LoginFlowEvent::Succeeded, LoginPollingQr);
    addTransition(LoginFetchingQr, LoginFlowEvent::ScheduleQrRetry, LoginFetchingQr);
    addTransition(LoginFetchingQr, LoginFlowEvent::RetryQr, LoginFetchingQr);
    // 轮询节奏归状态机：排期、取消、到点探测都是扫码态的自环。
    // 离开扫码态的边（成功/失效/刷新）由 net 层动作停表并作废在途回包。
    addTransition(LoginPollingQr, LoginFlowEvent::ScheduleQrPoll, LoginPollingQr);
    addTransition(LoginPollingQr, LoginFlowEvent::CancelQrPoll, LoginPollingQr);
    // P1-5：离开扫码页 → Idle，入口动作（BeginPassword/BeginSms）才有边可达。
    // 与 QrExpired 同样落到 Idle，语义不同：ExitQr 是用户主动切页，不发失败提示。
    addTransition(LoginPollingQr, LoginFlowEvent::ExitQr, LoginIdle);
    addTransition(LoginFetchingQr, LoginFlowEvent::ExitQr, LoginIdle);
    addTransition(LoginPollingQr, LoginFlowEvent::PollQr, LoginPollingQr);
    addTransition(LoginPollingQr, LoginFlowEvent::QrConfirmed, LoginEstablishingSession);
    addTransition(LoginPollingQr, LoginFlowEvent::QrExpired, LoginIdle);
    addTransition(LoginPollingQr, LoginFlowEvent::RefreshQr, LoginFetchingQr);

    addTransition(LoginLoggingOut, LoginFlowEvent::Succeeded, LoginIdle);
}

} // namespace core::loginflow
