#include <QtTest>

#include "core/orderflow/orderflow.h"

class OrderFlowTest : public QObject
{
    Q_OBJECT

private slots:
    void acceptsOrderLifecycle();
    void rejectsEventWithoutEdge();
    void takesBranchOnReadyToConfirm();
    void actionFailureFallsBackToFailed();
    void actionReadsAndWritesContext();
    void acceptsCandidateQueuePolling();
    void candidateRetryKeepsWaitingQueue();
    void resetReturnsToIdle();
};

void OrderFlowTest::acceptsOrderLifecycle()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));
    QCOMPARE(flow.state(), app::OrderFlowCheckingUser);
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowSubmitting);
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowInitializing);
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowCheckingOrder);
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowCheckingQueue);
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowConfirming);
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowWaitingQueue);
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowCheckingResult);
    QVERIFY(flow.dispatch(app::OrderEvent::Completed, ctx));
    QCOMPARE(flow.state(), app::OrderFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::rejectsEventWithoutEdge()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QVERIFY(!flow.dispatch(app::OrderEvent::ReadyToConfirm, ctx));
    QCOMPARE(flow.state(), app::OrderFlowIdle);
    QVERIFY(!flow.dispatch(app::OrderEvent::None, ctx));
    QCOMPARE(flow.state(), app::OrderFlowIdle);
}

void OrderFlowTest::takesBranchOnReadyToConfirm()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::OrderFlowCheckingOrder);

    QVERIFY(flow.dispatch(app::OrderEvent::ReadyToConfirm, ctx));
    QCOMPARE(flow.state(), app::OrderFlowConfirming);
}

void OrderFlowTest::actionFailureFallsBackToFailed()
{
    app::OrderFlow flow;
    app::FlowContext ctx;
    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));

    bool called = false;
    QVERIFY(flow.setAction(app::OrderFlowCheckingUser, app::OrderFlowSubmitting,
                           [&called](app::FlowContext &) {
                               called = true;
                               return false;
                           }));
    QVERIFY(!flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QVERIFY(called);
    QCOMPARE(flow.state(), app::OrderFlowFailed);
}

void OrderFlowTest::actionReadsAndWritesContext()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QVERIFY(flow.setAction(app::OrderFlowCheckingUser, app::OrderFlowSubmitting,
                           [](app::FlowContext &context) {
                               context.setValue(QStringLiteral("token"),
                                                QStringLiteral("t-1"));
                               return true;
                           }));
    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));
    QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    QCOMPARE(ctx.value<QString>(QStringLiteral("token")), QStringLiteral("t-1"));
}

void OrderFlowTest::acceptsCandidateQueuePolling()
{
    app::CandidateFlow flow;
    app::FlowContext ctx;

    QVERIFY(flow.dispatch(app::CandidateEvent::Begin, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::CandidateFlowCheckingQueue);
    QVERIFY(flow.dispatch(app::CandidateEvent::DiffDateRequired, ctx));
    QCOMPARE(flow.state(), app::CandidateFlowWaitingDiffDate);
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::CandidateFlowConfirming);
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::CandidateFlowWaitingQueue);
    QVERIFY(flow.dispatch(app::CandidateEvent::Completed, ctx));
    QCOMPARE(flow.state(), app::CandidateFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::candidateRetryKeepsWaitingQueue()
{
    app::CandidateFlow flow;
    app::FlowContext ctx;

    QVERIFY(flow.dispatch(app::CandidateEvent::Begin, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Succeeded, ctx));
    QCOMPARE(flow.state(), app::CandidateFlowWaitingQueue);

    int polls = 0;
    QVERIFY(flow.setAction(app::CandidateFlowWaitingQueue, app::CandidateFlowWaitingQueue,
                           [&polls](app::FlowContext &) {
                               ++polls;
                               return true;
                           }));
    QVERIFY(flow.dispatch(app::CandidateEvent::Retry, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Retry, ctx));
    QCOMPARE(polls, 2);
    QCOMPARE(flow.state(), app::CandidateFlowWaitingQueue);
}

void OrderFlowTest::resetReturnsToIdle()
{
    app::OrderFlow flow;
    app::CandidateFlow candidate;
    app::FlowContext ctx;

    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));
    for (int step = 0; step < 7; ++step) {
        QVERIFY(flow.dispatch(app::OrderEvent::Succeeded, ctx));
    }
    QCOMPARE(flow.state(), app::OrderFlowCheckingResult);
    QVERIFY(flow.dispatch(app::OrderEvent::Completed, ctx));
    QCOMPARE(flow.state(), app::OrderFlowSucceeded);
    QVERIFY(!flow.isActive());

    // 停止任务后复位：终态的 Succeeded 不能自己回到 Idle，必须靠 reset()。
    flow.reset();
    QCOMPARE(flow.state(), app::OrderFlowIdle);
    QVERIFY(!flow.isActive());
    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));
    QCOMPARE(flow.state(), app::OrderFlowCheckingUser);

    QVERIFY(candidate.dispatch(app::CandidateEvent::Begin, ctx));
    candidate.reset();
    QCOMPARE(candidate.state(), app::CandidateFlowIdle);
}

QTEST_APPLESS_MAIN(OrderFlowTest)

#include "tst_orderflow.moc"
