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
    void flowContextStoresTypedValues();
    void terminalHandlerRunsOncePerFailure();
    void terminalHandlerCoversCancel();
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

void OrderFlowTest::flowContextStoresTypedValues()
{
    app::FlowContext ctx;
    QVERIFY(ctx.sessionId.isEmpty());
    QVERIFY(ctx.value<QString>(QStringLiteral("reserve_no")).isEmpty());
    QCOMPARE(ctx.value<int>(QStringLiteral("missing"), 42), 42);

    ctx.sessionId = QStringLiteral("s-1");
    ctx.token = QStringLiteral("t-1");
    ctx.setValue(QStringLiteral("reserve_no"), QStringLiteral("E123"));
    QCOMPARE(ctx.value<QString>(QStringLiteral("reserve_no")), QStringLiteral("E123"));

    ctx.removeValue(QStringLiteral("reserve_no"));
    QVERIFY(ctx.value<QString>(QStringLiteral("reserve_no")).isEmpty());

    // clear() 只清 values：会话与令牌是这条流程的身份，跨状态必须保留。
    ctx.clear();
    QCOMPARE(ctx.sessionId, QStringLiteral("s-1"));
    QCOMPARE(ctx.token, QStringLiteral("t-1"));
    QVERIFY(ctx.values.isEmpty());
}

void OrderFlowTest::terminalHandlerRunsOncePerFailure()
{
    app::OrderFlow flow;
    app::FlowContext ctx;
    QList<app::OrderFlowState> terminals;
    flow.setTerminalHandler([&terminals](app::OrderFlowState state) { terminals.append(state); });

    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));
    QCOMPARE(flow.state(), app::OrderFlowCheckingUser);
    QVERIFY(flow.dispatch(app::OrderEvent::Failed, ctx));
    QCOMPARE(flow.state(), app::OrderFlowFailed);
    QCOMPARE(terminals, QList<app::OrderFlowState>{app::OrderFlowFailed});

    // 失败后迟到的回调再发 Failed 不应重复清理（否则统计会翻倍）。
    flow.dispatch(app::OrderEvent::Failed, ctx);
    QCOMPARE(terminals.size(), 1);

    // 新的一轮失败要再清理一次。
    QVERIFY(flow.dispatch(app::OrderEvent::Begin, ctx));
    QVERIFY(flow.dispatch(app::OrderEvent::Failed, ctx));
    QCOMPARE(terminals.size(), 2);
}

void OrderFlowTest::terminalHandlerCoversCancel()
{
    app::CandidateFlow flow;
    app::FlowContext ctx;
    QList<app::CandidateFlowState> terminals;
    flow.setTerminalHandler(
        [&terminals](app::CandidateFlowState state) { terminals.append(state); });

    QVERIFY(flow.dispatch(app::CandidateEvent::Begin, ctx));
    QVERIFY(flow.dispatch(app::CandidateEvent::Cancelled, ctx));
    QCOMPARE(flow.state(), app::CandidateFlowCancelled);
    QCOMPARE(terminals, QList<app::CandidateFlowState>{app::CandidateFlowCancelled});

    // 取消之后到达的失败事件不再清理。
    flow.dispatch(app::CandidateEvent::Failed, ctx);
    QCOMPARE(terminals.size(), 1);

    // 成功的终态不触发清理钩子。
    app::OrderFlow order;
    QList<app::OrderFlowState> orderTerminals;
    order.setTerminalHandler([&orderTerminals](app::OrderFlowState state) {
        orderTerminals.append(state);
    });
    QVERIFY(order.dispatch(app::OrderEvent::Begin, ctx));
    for (int step = 0; step < 7; ++step) {
        QVERIFY(order.dispatch(app::OrderEvent::Succeeded, ctx));
    }
    QVERIFY(order.dispatch(app::OrderEvent::Completed, ctx));
    QCOMPARE(order.state(), app::OrderFlowSucceeded);
    QVERIFY(orderTerminals.isEmpty());
}

QTEST_APPLESS_MAIN(OrderFlowTest)

#include "tst_orderflow.moc"
