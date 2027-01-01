#include <QtTest>

#include "core/payflow/payflow.h"

using namespace core::payflow;
using core::orderflow::DispatchResult;

#define STEP(flow, event, ctx) do { (void)(flow).dispatch(event, ctx); } while (false)

class PayFlowTest : public QObject
{
    Q_OBJECT

private slots:
    void orderFlowReachesPage();
    void candidateFlowReachesPage();
    void ipMayArriveBeforeForm();
    void lateIpDoesNotAdvance();
    void directOrderEntrySkipsQuery();
    void directCandidateEntrySkipsQuery();
    void noPendingOrderReturnsToIdle();
    void noPageReturnsToIdle();
    void failureTerminalRunsOnce();
    void actionFailureGoesToFailed();
    void reentryClearsRoundContext();
    void verdictsCoverReplyBranches();
    void rebirthFromSucceeded();
    void ipCompletedLatchSurvivesFailureAndResetsOnClear();
    void publicIpCacheFreshness();
    void retryCheckNewOnlyFromCheckingOrder();
};

void PayFlowTest::orderFlowReachesPage()
{
    PayFlow flow;
    PayContext context;

    QCOMPARE(flow.state(), PayIdle);
    QVERIFY(!flow.isActive());
    QCOMPARE(flow.dispatch(PayFlowEvent::BeginOrder, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayQueryingOrder);
    QVERIFY(flow.isActive());
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayStartingOrder);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayInitializingOrder);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayCheckingOrder);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayWaitingIp);
    QCOMPARE(flow.dispatch(PayFlowEvent::IpReady, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayOpeningPage);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PaySucceeded);
    QVERIFY(!flow.isActive());
}

void PayFlowTest::candidateFlowReachesPage()
{
    PayFlow flow;
    PayContext context;

    QCOMPARE(flow.dispatch(PayFlowEvent::BeginCandidate, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayQueryingCandidate);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayStartingCandidate);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayInitializingCandidate);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayCheckingCandidate);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayWaitingIp);
    QCOMPARE(flow.dispatch(PayFlowEvent::IpReady, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayOpeningPage);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PaySucceeded);
}

void PayFlowTest::ipMayArriveBeforeForm()
{
    PayFlow flow;
    PayContext context;

    STEP(flow, PayFlowEvent::BeginOrder, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    QCOMPARE(flow.state(), PayCheckingOrder);

    // 公网 IP 先到：只更新事实，不推进等待表单的步骤。
    context.publicIp = QStringLiteral("203.0.113.7");
    QCOMPARE(flow.dispatch(PayFlowEvent::IpReady, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayCheckingOrder);
    QCOMPARE(context.publicIp, QStringLiteral("203.0.113.7"));

    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayWaitingIp);
    QCOMPARE(flow.dispatch(PayFlowEvent::IpReady, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayOpeningPage);
}

void PayFlowTest::lateIpDoesNotAdvance()
{
    PayFlow flow;
    PayContext context;

    STEP(flow, PayFlowEvent::BeginOrder, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    QCOMPARE(flow.state(), PayWaitingIp);
    STEP(flow, PayFlowEvent::IpReady, context);
    QCOMPARE(flow.state(), PayOpeningPage);

    // 后到的 IP 回包落在自环上，不能重新发一次收银台请求。
    QCOMPARE(flow.dispatch(PayFlowEvent::IpReady, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayOpeningPage);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(PayFlowEvent::IpReady, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PaySucceeded);
}

void PayFlowTest::directOrderEntrySkipsQuery()
{
    PayFlow flow;
    PayContext context;

    QCOMPARE(flow.dispatch(PayFlowEvent::BeginOrderDirect, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayCheckingOrder);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayWaitingIp);
    QCOMPARE(flow.dispatch(PayFlowEvent::IpReady, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayOpeningPage);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PaySucceeded);
}

void PayFlowTest::directCandidateEntrySkipsQuery()
{
    PayFlow flow;
    PayContext context;

    QCOMPARE(flow.dispatch(PayFlowEvent::BeginCandidateDirect, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayInitializingCandidate);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayCheckingCandidate);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayWaitingIp);
}

void PayFlowTest::noPendingOrderReturnsToIdle()
{
    PayFlow flow;
    PayContext context;

    STEP(flow, PayFlowEvent::BeginOrder, context);
    QCOMPARE(flow.dispatch(PayFlowEvent::NoPendingOrder, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayIdle);

    STEP(flow, PayFlowEvent::BeginCandidate, context);
    QCOMPARE(flow.dispatch(PayFlowEvent::NoPendingOrder, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayIdle);
}

void PayFlowTest::noPageReturnsToIdle()
{
    PayFlow flow;
    PayContext context;

    STEP(flow, PayFlowEvent::BeginOrder, context);
    for (int i = 0; i < 4; ++i) {
        STEP(flow, PayFlowEvent::Succeeded, context);
    }
    QCOMPARE(flow.state(), PayWaitingIp);
    STEP(flow, PayFlowEvent::IpReady, context);
    QCOMPARE(flow.state(), PayOpeningPage);
    QCOMPARE(flow.dispatch(PayFlowEvent::NoPage, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayIdle);
}

void PayFlowTest::failureTerminalRunsOnce()
{
    PayFlow flow;
    PayContext context;
    int terminals = 0;
    core::FailureCategory seen = core::FailureCategory::None;
    flow.setTerminalHandler([&terminals, &seen](PayFlowState, core::FailureCategory category) {
        ++terminals;
        seen = category;
    });

    STEP(flow, PayFlowEvent::BeginOrder, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    context.failureCategory = core::FailureCategory::Transient;
    QCOMPARE(flow.dispatch(PayFlowEvent::Failed, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayFailed);
    QCOMPARE(terminals, 1);
    QCOMPARE(seen, core::FailureCategory::Transient);

    // 迟到的失败不能把同一轮再收尾一次。
    QCOMPARE(flow.dispatch(PayFlowEvent::Failed, context), DispatchResult::Rejected);
    QCOMPARE(terminals, 1);
}

void PayFlowTest::actionFailureGoesToFailed()
{
    PayFlow flow;
    PayContext context;
    int terminals = 0;
    flow.setTerminalHandler([&terminals](PayFlowState, core::FailureCategory) { ++terminals; });

    QVERIFY(flow.setAction(PayQueryingOrder, PayFlowEvent::Succeeded, PayStartingOrder,
                           [](PayContext &ctx) {
                               ctx.failureCategory = core::FailureCategory::BusinessRejected;
                               return false;
                           }));
    STEP(flow, PayFlowEvent::BeginOrder, context);
    QCOMPARE(flow.dispatch(PayFlowEvent::Succeeded, context),
             DispatchResult::ActionFailedTerminated);
    QCOMPARE(flow.state(), PayFailed);
    QCOMPARE(terminals, 1);
}

void PayFlowTest::reentryClearsRoundContext()
{
    PayFlow flow;
    PayContext context;

    QVERIFY(flow.setAction(PayIdle, PayFlowEvent::BeginOrder, PayQueryingOrder,
                           [](PayContext &ctx) { ctx.clear(); return true; }));
    context.sequenceNo = QStringLiteral("old-sequence");
    context.payForm.insert(QStringLiteral("tranData"), QStringLiteral("old-form"));
    context.publicIp = QStringLiteral("203.0.113.9");

    STEP(flow, PayFlowEvent::BeginOrder, context);
    QVERIFY(context.sequenceNo.isEmpty());
    QVERIFY(context.payForm.isEmpty());
    QVERIFY(context.publicIp.isEmpty());
    // IP 完成锁存也必须随新一轮清空，不能跨轮残留造成误补发。
    QVERIFY(!context.ipCompleted);
}

// IP 失败（publicIp 为空）也算「阶段完成」。payCheckNew/cpayCheck
// 到达 PayWaitingIp 后据此补发 IpReady；这里验证锁存与 publicIp 可独立，
// 且 clear() 会同时复位两者——这是「失败 IP 先到不卡死」的数据基础。
void PayFlowTest::ipCompletedLatchSurvivesFailureAndResetsOnClear()
{
    PayContext context;
    QVERIFY(!context.ipCompleted);
    QVERIFY(!context.hasPublicIp());

    // 失败回包：IP 为空但阶段完成。
    context.ipCompleted = true;
    QVERIFY(context.ipCompleted);
    QVERIFY(!context.hasPublicIp()); // 成功/失败可区分：锁存不依赖 publicIp

    // 新一轮清空后必须回到未就绪。
    context.clear();
    QVERIFY(!context.ipCompleted);
    QVERIFY(!context.hasPublicIp());
}

void PayFlowTest::verdictsCoverReplyBranches()
{
    QCOMPARE(judgeNoCompleteOrderReply(false, true), PayReplyVerdict::Failed);
    QCOMPARE(judgeNoCompleteOrderReply(true, false), PayReplyVerdict::NoPending);
    QCOMPARE(judgeNoCompleteOrderReply(true, true), PayReplyVerdict::Proceed);

    QCOMPARE(judgePayNoCompleteOrderReply(false, true, false), PayReplyVerdict::Failed);
    QCOMPARE(judgePayNoCompleteOrderReply(true, false, false), PayReplyVerdict::Failed);
    QCOMPARE(judgePayNoCompleteOrderReply(true, true, true), PayReplyVerdict::Failed);
    QCOMPARE(judgePayNoCompleteOrderReply(true, true, false), PayReplyVerdict::Proceed);

    QCOMPARE(judgeCandidateQueueReply(false, true, 1, true), PayReplyVerdict::Failed);
    QCOMPARE(judgeCandidateQueueReply(true, false, 1, true), PayReplyVerdict::NoPending);
    QCOMPARE(judgeCandidateQueueReply(true, true, 0, true), PayReplyVerdict::NoPending);
    QCOMPARE(judgeCandidateQueueReply(true, true, 1, false), PayReplyVerdict::NoPending);
    QCOMPARE(judgeCandidateQueueReply(true, true, 1, true), PayReplyVerdict::Proceed);

    QCOMPARE(judgeCandidatePayReply(false, true, true), PayReplyVerdict::Failed);
    QCOMPARE(judgeCandidatePayReply(true, false, true), PayReplyVerdict::Failed);
    QCOMPARE(judgeCandidatePayReply(true, true, false), PayReplyVerdict::Failed);
    QCOMPARE(judgeCandidatePayReply(true, true, true), PayReplyVerdict::Proceed);

    core::ReplyResult ok;
    ok.kind = core::ReplyKind::Ok;
    core::ReplyResult httpError;
    httpError.kind = core::ReplyKind::HttpStatusError;
    core::ReplyResult transportFailed;
    transportFailed.kind = core::ReplyKind::TransportError;
    transportFailed.category = core::FailureCategory::Transient;
    transportFailed.detail = QStringLiteral("timeout");

    QCOMPARE(judgePayWebBusinessReply(transportFailed, false, false),
             PayPageVerdict::TransportFailed);
    // HTTP 错误/重定向超限等不再静默吞成 NoPage，必须走失败终态。
    QCOMPARE(judgePayWebBusinessReply(httpError, false, false), PayPageVerdict::Failed);
    core::ReplyResult redirectLimit;
    redirectLimit.kind = core::ReplyKind::RedirectLimit;
    QCOMPARE(judgePayWebBusinessReply(redirectLimit, false, false), PayPageVerdict::Failed);
    QCOMPARE(judgePayWebBusinessReply(ok, false, false), PayPageVerdict::NoPage);
    QCOMPARE(judgePayWebBusinessReply(ok, true, true), PayPageVerdict::Failed);
    QCOMPARE(judgePayWebBusinessReply(ok, true, false), PayPageVerdict::PageReady);
}

void PayFlowTest::rebirthFromSucceeded()
{
    PayFlow flow;
    PayContext context;

    STEP(flow, PayFlowEvent::BeginOrder, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Failed, context);
    QCOMPARE(flow.state(), PayFailed);
    QCOMPARE(flow.dispatch(PayFlowEvent::BeginCandidate, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayQueryingCandidate);
    QVERIFY(flow.isActive());
}

void PayFlowTest::publicIpCacheFreshness()
{
    const QString ip = QStringLiteral("203.0.113.7");
    const qint64 fetched = 10'000'000;

    // 空 IP 永不命中；时间戳未记录（0）不命中。
    QVERIFY(!publicIpCacheFresh(QString(), fetched, fetched));
    QVERIFY(!publicIpCacheFresh(ip, 0, fetched));

    // 边界内命中：刚取到、TTL 内任意时刻。
    QVERIFY(publicIpCacheFresh(ip, fetched, fetched));
    QVERIFY(publicIpCacheFresh(ip, fetched, fetched + kPublicIpCacheTtlMs - 1));

    // TTL 到期那一刻起不命中（严格小于 ttl）。
    QVERIFY(!publicIpCacheFresh(ip, fetched, fetched + kPublicIpCacheTtlMs));
    QVERIFY(!publicIpCacheFresh(ip, fetched, fetched + kPublicIpCacheTtlMs + 1));

    // 时钟回拨（now 早于取到时刻）不命中，避免用未来时间戳长期复用。
    QVERIFY(!publicIpCacheFresh(ip, fetched, fetched - 1));

    // 自定义 TTL 生效。
    QVERIFY(publicIpCacheFresh(ip, fetched, fetched + 999, 1000));
    QVERIFY(!publicIpCacheFresh(ip, fetched, fetched + 1000, 1000));
}

void PayFlowTest::retryCheckNewOnlyFromCheckingOrder()
{
    PayFlow flow;
    PayContext context;

    // 只有 PayCheckingOrder 的只读 checkNew 允许原地重试。
    QVERIFY(!flow.canRetry());
    QCOMPARE(flow.dispatch(PayFlowEvent::RetryCheckNew, context), DispatchResult::Rejected);

    STEP(flow, PayFlowEvent::BeginOrder, context);
    QVERIFY(!flow.canRetry());
    QCOMPARE(flow.dispatch(PayFlowEvent::RetryCheckNew, context), DispatchResult::Rejected);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    STEP(flow, PayFlowEvent::Succeeded, context);
    QCOMPARE(flow.state(), PayCheckingOrder);
    QVERIFY(flow.canRetry());

    context.payFormEmptyRetries = 2;
    QCOMPARE(flow.dispatch(PayFlowEvent::RetryCheckNew, context), DispatchResult::Accepted);
    QCOMPARE(flow.state(), PayCheckingOrder);
    QVERIFY(flow.canRetry());

    // 越过 checkNew 后不再允许重查，有副作用的步骤不重试。
    STEP(flow, PayFlowEvent::Succeeded, context);
    QCOMPARE(flow.state(), PayWaitingIp);
    QVERIFY(!flow.canRetry());
    QCOMPARE(flow.dispatch(PayFlowEvent::RetryCheckNew, context), DispatchResult::Rejected);

    context.clear();
    QCOMPARE(context.payFormEmptyRetries, 0);
}

QTEST_MAIN(PayFlowTest)
#include "tst_payflow.moc"
