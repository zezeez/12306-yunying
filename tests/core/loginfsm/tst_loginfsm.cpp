#include <QtTest>

#include "core/login/login_fsm.h"

using namespace core::loginflow;
using core::orderflow::DispatchResult;

#define STEP(flow, event, ctx) do { (void)(flow).dispatch(event, ctx); } while (false)

class LoginFlowTest : public QObject
{
    Q_OBJECT

private slots:
    void passwordFlowReachesSuccess();
    void uamBranchSharesTail();
    void localReplyCanSwitchToUamInSameRound();
    void precheckNeedsSms();
    // B4：只有 WaitingSms 接受发码入口，界面据此在"被接受后"才启动倒计时。
    void canSendSmsOnlyInWaitingSms();
    void confProbeBranches();
    void noSessionAndLostSessionReturnToIdle();
    void beginConfOnlyFromIdleOrTerminal();
    void beginQrPreemptsBackgroundChecks();
    void qrFlowReachesSuccess();
    void qrRetryAndExpiryStayInQrBranch();
    void qrPollScheduleAndCancelStayInQrBranch();
    void qrPollBackoffIncreasesAndCaps();
    void logoutEndsAnyState();
    void failureTerminalRunsOnce();
    void actionFailureGoesToFailed();
    void reentryClearsRoundContext();
    void verdictsFollowBrowserCapture();
    void lateRepliesAreRejected();
    void diagnosticNamesCoverAllStatesAndEvents();
};

void LoginFlowTest::passwordFlowReachesSuccess()
{
    LoginFlow flow;
    LoginContext context;

    QCOMPARE(flow.state(), LoginIdle);
    QVERIFY(!flow.isActive());
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginPassword, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSubmittingPassword);
    QVERIFY(flow.isActive());
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSucceeded);
    QVERIFY(!flow.isActive());
}

void LoginFlowTest::uamBranchSharesTail()
{
    LoginFlow flow;
    LoginContext context;

    STEP(flow, LoginFlowEvent::BeginPassword, context);
    QCOMPARE(flow.dispatch(LoginFlowEvent::UamPrechecked, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSubmittingUam);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginEstablishingSession);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFetchingToken);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginAuthorizingClient);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginProbingConf);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSucceeded);
}

void LoginFlowTest::localReplyCanSwitchToUamInSameRound()
{
    LoginFlow flow;
    LoginContext context;
    context.uam = false;

    STEP(flow, LoginFlowEvent::BeginPassword, context);
    // uamflag=1：同一轮里换编码重走前置校验，不是新开一轮。
    QCOMPARE(flow.dispatch(LoginFlowEvent::NeedUam, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSubmittingPassword);
    QCOMPARE(flow.dispatch(LoginFlowEvent::UamPrechecked, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSubmittingUam);
}

void LoginFlowTest::precheckNeedsSms()
{
    LoginFlow flow;
    LoginContext context;

    STEP(flow, LoginFlowEvent::BeginPassword, context);
    QCOMPARE(flow.dispatch(LoginFlowEvent::NeedSms, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginWaitingSms);
    QCOMPARE(flow.dispatch(LoginFlowEvent::SmsRequested, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginWaitingSms);
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginSms, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSubmittingSms);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginEstablishingSession);
}

void LoginFlowTest::canSendSmsOnlyInWaitingSms()
{
    LoginFlow flow;
    LoginContext context;

    // 空闲、密码提交中都不接受发码；界面此时若先启动倒计时会得到拒绝回执。
    QVERIFY(!flow.canSendSms());
    QCOMPARE(flow.dispatch(LoginFlowEvent::SmsRequested, context), DispatchResult::Rejected);
    STEP(flow, LoginFlowEvent::BeginPassword, context);
    QVERIFY(!flow.canSendSms());
    QCOMPARE(flow.dispatch(LoginFlowEvent::SmsRequested, context), DispatchResult::Rejected);

    // 只有走到 WaitingSms 才被接受；再发一次会被拒绝（已 Begin 后进 SubmittingSms）。
    STEP(flow, LoginFlowEvent::NeedSms, context);
    QCOMPARE(flow.state(), LoginWaitingSms);
    QVERIFY(flow.canSendSms());
    QCOMPARE(flow.dispatch(LoginFlowEvent::SmsRequested, context), DispatchResult::Accepted);
    STEP(flow, LoginFlowEvent::BeginSms, context);
    QVERIFY(!flow.canSendSms());
}

void LoginFlowTest::confProbeBranches()
{
    LoginFlow flow;
    LoginContext context;

    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginConf, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginProbingConf);
    // 已登录：conf 回包就是终点，不再多走一遍 tk。
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSucceeded);

    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginConf, context), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(LoginFlowEvent::NeedUam, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginCheckingUam);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFetchingToken);
}

void LoginFlowTest::noSessionAndLostSessionReturnToIdle()
{
    LoginFlow flow;
    LoginContext context;

    STEP(flow, LoginFlowEvent::BeginConf, context);
    QCOMPARE(flow.dispatch(LoginFlowEvent::NoSession, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginIdle);
    QVERIFY(!flow.isActive());

    STEP(flow, LoginFlowEvent::BeginConf, context);
    STEP(flow, LoginFlowEvent::NeedUam, context);
    QCOMPARE(flow.dispatch(LoginFlowEvent::SessionLost, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginIdle);
}

void LoginFlowTest::beginConfOnlyFromIdleOrTerminal()
{
    LoginFlow flow;
    LoginContext context;

    QVERIFY(flow.canBeginConf());
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginConf, context), DispatchResult::Accepted);
    QVERIFY(!flow.canBeginConf());

    STEP(flow, LoginFlowEvent::NeedUam, context);
    QCOMPARE(flow.state(), LoginCheckingUam);
    // 保活回包在本轮 UAM 校验途中迟到的 BeginConf 必须被拒：
    // 让正在跑的登录自己走完，不能被旁路事实重置。
    QVERIFY(!flow.canBeginConf());
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginConf, context), DispatchResult::Rejected);
    QCOMPARE(flow.state(), LoginCheckingUam);

    // 会话失效回到 idle 后，重探才重新开放。
    QCOMPARE(flow.dispatch(LoginFlowEvent::SessionLost, context), DispatchResult::Accepted);
    QVERIFY(flow.canBeginConf());
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginConf, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginProbingConf);
}

void LoginFlowTest::beginQrPreemptsBackgroundChecks()
{
    LoginFlow flow;
    LoginContext context;

    STEP(flow, LoginFlowEvent::BeginConf, context);
    QCOMPARE(flow.state(), LoginProbingConf);
    // 用户切到扫码页：后台 conf 探测必须让位，否则二维码不会出现。
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginQr, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFetchingQr);
    // LoginFetchingQr 自己有 Succeeded 出边（取码成功），状态机挡不住迟到的
    // conf 回包——这正是 getLoginConfReply() 必须按状态隔离它的原因。
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginPollingQr);

    LoginFlow uamFlow;
    LoginContext uamContext;
    STEP(uamFlow, LoginFlowEvent::BeginConf, uamContext);
    STEP(uamFlow, LoginFlowEvent::NeedUam, uamContext);
    QCOMPARE(uamFlow.state(), LoginCheckingUam);
    QCOMPARE(uamFlow.dispatch(LoginFlowEvent::BeginQr, uamContext), DispatchResult::Accepted);
    QCOMPARE(uamFlow.state(), LoginFetchingQr);
}

void LoginFlowTest::qrFlowReachesSuccess()
{
    LoginFlow flow;
    LoginContext context;

    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginQr, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFetchingQr);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginPollingQr);

    // 排期/取消/到点探测都是扫码态自环：节奏由状态机拥有，视图不参与。
    QCOMPARE(flow.dispatch(LoginFlowEvent::ScheduleQrPoll, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginPollingQr);
    QCOMPARE(flow.dispatch(LoginFlowEvent::PollQr, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginPollingQr);
    QCOMPARE(flow.dispatch(LoginFlowEvent::CancelQrPoll, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginPollingQr);

    QCOMPARE(flow.dispatch(LoginFlowEvent::QrConfirmed, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginEstablishingSession);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    QCOMPARE(flow.state(), LoginSucceeded);
}

void LoginFlowTest::qrRetryAndExpiryStayInQrBranch()
{
    LoginFlow flow;
    LoginContext context;

    STEP(flow, LoginFlowEvent::BeginQr, context);
    context.qrRetry = 1;
    QCOMPARE(flow.dispatch(LoginFlowEvent::ScheduleQrRetry, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFetchingQr);
    // 定时器回来只发请求，不重排定时器，也不另起一轮。
    QCOMPARE(flow.dispatch(LoginFlowEvent::RetryQr, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFetchingQr);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginPollingQr);

    QCOMPARE(flow.dispatch(LoginFlowEvent::QrExpired, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginIdle);

    STEP(flow, LoginFlowEvent::BeginQr, context);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    QVERIFY(flow.setAction(LoginPollingQr, LoginFlowEvent::RefreshQr, LoginFetchingQr,
                           [](LoginContext &ctx) { ctx.qrRetry = 0; return true; }));
    QCOMPARE(flow.dispatch(LoginFlowEvent::RefreshQr, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFetchingQr);
    QCOMPARE(context.qrRetry, 0);
}

void LoginFlowTest::qrPollScheduleAndCancelStayInQrBranch()
{
    LoginFlow flow;
    LoginContext context;
    STEP(flow, LoginFlowEvent::BeginQr, context);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    QCOMPARE(flow.state(), LoginPollingQr);
    QVERIFY(flow.canScheduleQrPoll());
    QVERIFY(flow.canCancelQrPoll());

    // 扫码中反复排期/取消不会开新轮次，也不会推进到别的步骤。
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(flow.dispatch(LoginFlowEvent::CancelQrPoll, context), DispatchResult::Accepted);
        QCOMPARE(flow.state(), LoginPollingQr);
        QCOMPARE(flow.dispatch(LoginFlowEvent::ScheduleQrPoll, context), DispatchResult::Accepted);
        QCOMPARE(flow.state(), LoginPollingQr);
    }

    // 非扫码态的暂停/恢复意图被拒绝：视图不能越过状态机改节奏。
    QCOMPARE(flow.dispatch(LoginFlowEvent::QrExpired, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginIdle);
    QVERIFY(!flow.canScheduleQrPoll());
    QVERIFY(!flow.canCancelQrPoll());
    QCOMPARE(flow.dispatch(LoginFlowEvent::ScheduleQrPoll, context), DispatchResult::Rejected);
    QCOMPARE(flow.dispatch(LoginFlowEvent::CancelQrPoll, context), DispatchResult::Rejected);
}

void LoginFlowTest::qrPollBackoffIncreasesAndCaps()
{
    QCOMPARE(qrPollDelayMs(0), 1000);
    QCOMPARE(qrPollDelayMs(1), 2000);
    QCOMPARE(qrPollDelayMs(2), 3000);
    QCOMPARE(qrPollDelayMs(3), 4000);
    QCOMPARE(qrPollDelayMs(4), 5000);
    QCOMPARE(qrPollDelayMs(9), 5000);
    QCOMPARE(qrPollDelayMs(-1), 1000);

    // checkqr 的 0/1 与网络抖动都转成 PollAgain，由状态机排下一次；
    // 2/3/5 是终局事实，不再排期。
    QCOMPARE(eventOf(judgeQrCheckReply(true, 0)), LoginFlowEvent::ScheduleQrPoll);
    QCOMPARE(eventOf(judgeQrCheckReply(true, 1)), LoginFlowEvent::ScheduleQrPoll);
    QCOMPARE(eventOf(judgeQrCheckReply(false, 0)), LoginFlowEvent::ScheduleQrPoll);
    QCOMPARE(eventOf(judgeQrCheckReply(true, 2)), LoginFlowEvent::QrConfirmed);
    QCOMPARE(eventOf(judgeQrCheckReply(true, 3)), LoginFlowEvent::QrExpired);
}

void LoginFlowTest::logoutEndsAnyState()
{
    LoginFlow flow;
    LoginContext context;

    STEP(flow, LoginFlowEvent::BeginPassword, context);
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginLogout, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginLoggingOut);
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginIdle);
    QVERIFY(!flow.isActive());

    STEP(flow, LoginFlowEvent::BeginQr, context);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginLogout, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginLoggingOut);
}

void LoginFlowTest::failureTerminalRunsOnce()
{
    LoginFlow flow;
    LoginContext context;
    int terminals = 0;
    core::FailureCategory seen = core::FailureCategory::None;
    flow.setTerminalHandler([&terminals, &seen](LoginFlowState, core::FailureCategory category) {
        ++terminals;
        seen = category;
    });

    STEP(flow, LoginFlowEvent::BeginPassword, context);
    context.failureCategory = core::FailureCategory::BusinessRejected;
    QCOMPARE(flow.dispatch(LoginFlowEvent::Failed, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginFailed);
    QCOMPARE(terminals, 1);
    QCOMPARE(seen, core::FailureCategory::BusinessRejected);

    // 迟到的失败不能再收尾一次；失败态仍可开新一轮。
    QCOMPARE(flow.dispatch(LoginFlowEvent::Failed, context), DispatchResult::Rejected);
    QCOMPARE(terminals, 1);
    QCOMPARE(flow.dispatch(LoginFlowEvent::BeginPassword, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), LoginSubmittingPassword);
}

void LoginFlowTest::actionFailureGoesToFailed()
{
    LoginFlow flow;
    LoginContext context;
    int terminals = 0;
    flow.setTerminalHandler([&terminals](LoginFlowState, core::FailureCategory) { ++terminals; });

    QVERIFY(flow.setAction(LoginSubmittingPassword, LoginFlowEvent::UamPrechecked,
                           LoginSubmittingUam, [](LoginContext &ctx) {
                               ctx.failureCategory = core::FailureCategory::Protocol;
                               return false;
                           }));
    STEP(flow, LoginFlowEvent::BeginPassword, context);
    QCOMPARE(flow.dispatch(LoginFlowEvent::UamPrechecked, context),
             DispatchResult::ActionFailedTerminated);
    QCOMPARE(flow.state(), LoginFailed);
    QCOMPARE(terminals, 1);
}

void LoginFlowTest::reentryClearsRoundContext()
{
    LoginFlow flow;
    LoginContext context;

    QVERIFY(flow.setAction(LoginIdle, LoginFlowEvent::BeginPassword, LoginSubmittingPassword,
                           [](LoginContext &ctx) { ctx.clear(); return true; }));
    context.uam = true;
    context.smsCode = QStringLiteral("654321");
    context.qrUuid = QStringLiteral("old-uuid");
    context.apptk = QStringLiteral("old-tk");
    context.qrRetry = 3;

    STEP(flow, LoginFlowEvent::BeginPassword, context);
    QVERIFY(!context.uam);
    QVERIFY(context.smsCode.isEmpty());
    QVERIFY(context.qrUuid.isEmpty());
    QVERIFY(context.apptk.isEmpty());
    QCOMPARE(context.qrRetry, 0);
}

void LoginFlowTest::verdictsFollowBrowserCapture()
{
    LocalLoginReply local;
    local.accepted = true;
    local.loginOk = true;
    QCOMPARE(judgeLocalLoginReply(local), LoginVerdict::Proceed);
    local.loginOk = false;
    local.uamRequired = true;
    QCOMPARE(judgeLocalLoginReply(local), LoginVerdict::NeedUam);
    local.uamRequired = false;
    local.notice = QStringLiteral("非法请求");
    QCOMPARE(judgeLocalLoginReply(local), LoginVerdict::Failed);
    local.accepted = false;
    QCOMPARE(judgeLocalLoginReply(local), LoginVerdict::Failed);

    // N26：前置校验 0 只代表"可以去提交 web/login"，绝不能等于登录成功；
    // 1/2 需滑块/图形验证（尚未接入前明确失败），3 才是要短信。
    QCOMPARE(judgePasswordPrecheckReply(true, 0, 0), LoginVerdict::UamPrechecked);
    QCOMPARE(judgePasswordPrecheckReply(true, 0, 1), LoginVerdict::Failed);
    QCOMPARE(judgePasswordPrecheckReply(true, 0, 2), LoginVerdict::Failed);
    QCOMPARE(judgePasswordPrecheckReply(true, 0, 3), LoginVerdict::NeedSms);
    QCOMPARE(judgePasswordPrecheckReply(false, 0, 0), LoginVerdict::Failed);
    QCOMPARE(judgePasswordPrecheckReply(true, 1, 0), LoginVerdict::Failed);

    QCOMPARE(judgeUamPasswordReply(true, 0), LoginVerdict::Proceed);
    QCOMPARE(judgeUamPasswordReply(true, 101), LoginVerdict::Ignore);
    QCOMPARE(judgeUamPasswordReply(true, 91), LoginVerdict::Ignore);
    QCOMPARE(judgeUamPasswordReply(true, 30), LoginVerdict::Failed);
    QCOMPARE(judgeUamPasswordReply(false, 0), LoginVerdict::Failed);

    QCOMPARE(judgeWebLoginReply(true), LoginVerdict::Proceed);
    QCOMPARE(judgeWebLoginReply(false), LoginVerdict::Failed);
    QCOMPARE(judgeUamtkReply(true, 0, true), LoginVerdict::Proceed);
    QCOMPARE(judgeUamtkReply(true, 0, false), LoginVerdict::Failed);
    QCOMPARE(judgeClientAuthReply(true, 0), LoginVerdict::Proceed);
    QCOMPARE(judgeClientAuthReply(true, 1), LoginVerdict::Failed);

    QCOMPARE(judgeLoginConfReply(true, true, false), LoginVerdict::Proceed);
    QCOMPARE(judgeLoginConfReply(true, false, true), LoginVerdict::NeedUam);
    QCOMPARE(judgeLoginConfReply(true, false, false), LoginVerdict::NoSession);
    QCOMPARE(judgeLoginConfReply(false, true, true), LoginVerdict::Failed);
    QCOMPARE(judgeUamtkStaticReply(true, 0), LoginVerdict::Proceed);
    QCOMPARE(judgeUamtkStaticReply(true, 1), LoginVerdict::SessionLost);

    QCOMPARE(judgeQrFetchReply(true, 0, false, 0, 3), LoginVerdict::Proceed);
    QCOMPARE(judgeQrFetchReply(false, 0, true, 1, 3), LoginVerdict::Retry);
    QCOMPARE(judgeQrFetchReply(false, 0, true, 4, 3), LoginVerdict::Failed);
    QCOMPARE(judgeQrFetchReply(false, 0, false, 1, 3), LoginVerdict::Failed);
    QCOMPARE(judgeQrFetchReply(true, 1, false, 1, 3), LoginVerdict::Failed);

    // checkqr 的状态码就是 result_code：0 待扫、1 已扫、2 已确认、3/5 失效。
    QCOMPARE(judgeQrCheckReply(true, 2), LoginVerdict::QrConfirmed);
    QCOMPARE(judgeQrCheckReply(true, 3), LoginVerdict::QrExpired);
    QCOMPARE(judgeQrCheckReply(true, 5), LoginVerdict::QrExpired);
    QCOMPARE(judgeQrCheckReply(true, 1), LoginVerdict::PollAgain);
    QCOMPARE(judgeQrCheckReply(true, 0), LoginVerdict::PollAgain);
    QCOMPARE(judgeQrCheckReply(false, 2), LoginVerdict::PollAgain);
    QCOMPARE(judgeLogoutReply(true), LoginVerdict::Proceed);
    QCOMPARE(judgeLogoutReply(false), LoginVerdict::Failed);

    QCOMPARE(eventOf(LoginVerdict::Proceed), LoginFlowEvent::Succeeded);
    QCOMPARE(eventOf(LoginVerdict::UamPrechecked), LoginFlowEvent::UamPrechecked);
    QCOMPARE(eventOf(LoginVerdict::Retry), LoginFlowEvent::ScheduleQrRetry);
    QCOMPARE(eventOf(LoginVerdict::Ignore), LoginFlowEvent::None);
    QCOMPARE(eventOf(LoginVerdict::Failed), LoginFlowEvent::Failed);
}

void LoginFlowTest::lateRepliesAreRejected()
{
    LoginFlow flow;
    LoginContext context;

    // 还没有任何一步发出去时来的成功回包，不能凭空开一轮。
    QCOMPARE(flow.dispatch(LoginFlowEvent::Succeeded, context), DispatchResult::Rejected);
    QCOMPARE(flow.state(), LoginIdle);

    STEP(flow, LoginFlowEvent::BeginPassword, context);
    STEP(flow, LoginFlowEvent::Succeeded, context);
    QCOMPARE(flow.state(), LoginSucceeded);
    // 登录成功后迟到的步骤回包不能再推进状态。
    QCOMPARE(flow.dispatch(LoginFlowEvent::QrConfirmed, context), DispatchResult::Rejected);
    QCOMPARE(flow.state(), LoginSucceeded);
}

void LoginFlowTest::diagnosticNamesCoverAllStatesAndEvents()
{
    const QList<LoginFlowState> states = {
        LoginIdle, LoginProbingConf, LoginCheckingUam, LoginSubmittingPassword,
        LoginSubmittingUam, LoginSubmittingSms, LoginWaitingSms, LoginEstablishingSession,
        LoginFetchingToken, LoginAuthorizingClient, LoginFetchingQr, LoginPollingQr,
        LoginLoggingOut, LoginSucceeded, LoginFailed, LoginCancelled,
    };
    QSet<QString> seenStates;
    for (LoginFlowState state : states) {
        const QString name = QString::fromLatin1(loginFlowStateName(state));
        QVERIFY2(!name.isEmpty() && name != QStringLiteral("Unknown"), qPrintable(name));
        QVERIFY2(!seenStates.contains(name), qPrintable(name));
        seenStates.insert(name);
    }
    QCOMPARE(seenStates.size(), states.size());

    const QList<LoginFlowEvent> events = {
        LoginFlowEvent::None, LoginFlowEvent::BeginConf, LoginFlowEvent::BeginPassword,
        LoginFlowEvent::BeginSms, LoginFlowEvent::SmsRequested, LoginFlowEvent::BeginQr,
        LoginFlowEvent::RefreshQr, LoginFlowEvent::RetryQr, LoginFlowEvent::ScheduleQrRetry,
        LoginFlowEvent::ScheduleQrPoll, LoginFlowEvent::CancelQrPoll,
        LoginFlowEvent::PollQr, LoginFlowEvent::Succeeded, LoginFlowEvent::UamPrechecked,
        LoginFlowEvent::NeedUam, LoginFlowEvent::NeedSms, LoginFlowEvent::QrConfirmed,
        LoginFlowEvent::QrExpired, LoginFlowEvent::NoSession, LoginFlowEvent::SessionLost,
        LoginFlowEvent::BeginLogout, LoginFlowEvent::Failed,
    };
    QSet<QString> seenEvents;
    for (LoginFlowEvent event : events) {
        const QString name = QString::fromLatin1(loginFlowEventName(event));
        QVERIFY2(!name.isEmpty() && name != QStringLiteral("Unknown"), qPrintable(name));
        QVERIFY2(!seenEvents.contains(name), qPrintable(name));
        seenEvents.insert(name);
    }
    QCOMPARE(seenEvents.size(), events.size());
}

QTEST_MAIN(LoginFlowTest)
#include "tst_loginfsm.moc"
