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
    void dispatchResultDistinguishesRejectionFromActionFailure();
    void setActionGuardAllowsTerminalReentry();
    void terminalHandlerRunsOncePerFailure();
    void terminalHandlerCoversCancel();
};

void OrderFlowTest::acceptsOrderLifecycle()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowCheckingUser);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowSubmitting);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowInitializing);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowCheckingOrder);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowCheckingQueue);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowConfirming);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowWaitingQueue);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowCheckingResult);
    QCOMPARE(flow.dispatch(app::OrderEvent::Completed, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::rejectsEventWithoutEdge()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QCOMPARE(flow.dispatch(app::OrderEvent::ReadyToConfirm, ctx), app::DispatchResult::Rejected);
    QCOMPARE(flow.state(), app::OrderFlowIdle);
    QCOMPARE(flow.dispatch(app::OrderEvent::None, ctx), app::DispatchResult::Rejected);
    QCOMPARE(flow.state(), app::OrderFlowIdle);
}

void OrderFlowTest::takesBranchOnReadyToConfirm()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowCheckingOrder);

    QCOMPARE(flow.dispatch(app::OrderEvent::ReadyToConfirm, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowConfirming);
}

void OrderFlowTest::actionFailureFallsBackToFailed()
{
    app::OrderFlow flow;
    app::FlowContext ctx;
    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);

    bool called = false;
    QVERIFY(flow.setAction(app::OrderFlowCheckingUser, app::OrderFlowSubmitting,
                           [&called](app::FlowContext &) {
                               called = true;
                               return false;
                           }));
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx),
             app::DispatchResult::ActionFailed);
    QVERIFY(called);
    QCOMPARE(flow.state(), app::OrderFlowFailed);
}

void OrderFlowTest::actionReadsAndWritesContext()
{
    app::OrderFlow flow;
    app::FlowContext ctx;

    QVERIFY(flow.setAction(app::OrderFlowCheckingUser, app::OrderFlowSubmitting,
                           [](app::FlowContext &context) {
                               context.setValue(app::flowkeys::kToken,
                                                QStringLiteral("t-1"));
                               return true;
                           }));
    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(ctx.value<QString>(app::flowkeys::kToken), QStringLiteral("t-1"));
}

void OrderFlowTest::acceptsCandidateQueuePolling()
{
    app::CandidateFlow flow;
    app::FlowContext ctx;

    QCOMPARE(flow.dispatch(app::CandidateEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::CandidateFlowCheckingQueue);
    QCOMPARE(flow.dispatch(app::CandidateEvent::DiffDateRequired, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::CandidateFlowWaitingDiffDate);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::CandidateFlowConfirming);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::CandidateFlowWaitingQueue);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Completed, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::CandidateFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::candidateRetryKeepsWaitingQueue()
{
    app::CandidateFlow flow;
    app::FlowContext ctx;

    QCOMPARE(flow.dispatch(app::CandidateEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::CandidateFlowWaitingQueue);

    int polls = 0;
    QVERIFY(flow.setAction(app::CandidateFlowWaitingQueue, app::CandidateFlowWaitingQueue,
                           [&polls](app::FlowContext &) {
                               ++polls;
                               return true;
                           }));
    QCOMPARE(flow.dispatch(app::CandidateEvent::Retry, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Retry, ctx), app::DispatchResult::Accepted);
    QCOMPARE(polls, 2);
    QCOMPARE(flow.state(), app::CandidateFlowWaitingQueue);
}

void OrderFlowTest::resetReturnsToIdle()
{
    app::OrderFlow flow;
    app::CandidateFlow candidate;
    app::FlowContext ctx;

    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    }
    QCOMPARE(flow.state(), app::OrderFlowCheckingResult);
    QCOMPARE(flow.dispatch(app::OrderEvent::Completed, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowSucceeded);
    QVERIFY(!flow.isActive());

    // 停止任务后复位：终态的 Succeeded 不能自己回到 Idle，必须靠 reset()。
    flow.reset();
    QCOMPARE(flow.state(), app::OrderFlowIdle);
    QVERIFY(!flow.isActive());
    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowCheckingUser);

    QCOMPARE(candidate.dispatch(app::CandidateEvent::Begin, ctx), app::DispatchResult::Accepted);
    candidate.reset();
    QCOMPARE(candidate.state(), app::CandidateFlowIdle);
}

void OrderFlowTest::flowContextStoresTypedValues()
{
    app::FlowContext ctx;
    QVERIFY(ctx.sessionId.isEmpty());
    QVERIFY(ctx.value<QString>(app::flowkeys::kReserveNo).isEmpty());
    QCOMPARE(ctx.value<int>(QStringLiteral("missing"), 42), 42);

    ctx.sessionId = QStringLiteral("s-1");
    ctx.token = QStringLiteral("t-1");
    ctx.setValue(app::flowkeys::kReserveNo, QStringLiteral("E123"));
    QCOMPARE(ctx.value<QString>(app::flowkeys::kReserveNo), QStringLiteral("E123"));

    ctx.removeValue(app::flowkeys::kReserveNo);
    QVERIFY(ctx.value<QString>(app::flowkeys::kReserveNo).isEmpty());

    // clear() 只清 values：会话与令牌是这条流程的身份，跨状态必须保留。
    ctx.clear();
    QCOMPARE(ctx.sessionId, QStringLiteral("s-1"));
    QCOMPARE(ctx.token, QStringLiteral("t-1"));
    QVERIFY(ctx.values.isEmpty());
}

void OrderFlowTest::setActionGuardAllowsTerminalReentry()
{
    // Succeeded 没有 Failed 边，但它的入边是“开新一轮”：动作失败时状态留在
    // Succeeded，调用方拿到 ActionFailed 即可，所以这条边允许挂动作。
    app::OrderFlow flow;
    QVERIFY(flow.setAction(app::OrderFlowSucceeded, app::OrderFlowCheckingUser,
                           [](app::FlowContext &) { return false; }));

    // 运行期验证同一语义：先把流程推到 Succeeded，再 Begin 一次，
    // 动作失败不推进状态，也不会报成 Accepted。
    app::FlowContext ctx;
    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(flow.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    }
    QCOMPARE(flow.dispatch(app::OrderEvent::Completed, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowSucceeded);
    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::ActionFailed);
    QCOMPARE(flow.state(), app::OrderFlowSucceeded);

    // 从 Succeeded 出发的普通边不存在，注册仍然被拒绝。
    QVERIFY(!flow.setAction(app::OrderFlowSucceeded, app::OrderFlowSubmitting,
                            [](app::FlowContext &) { return true; }));
    // 有 err 边的状态仍可正常注册。
    QVERIFY(flow.setAction(app::OrderFlowIdle, app::OrderFlowCheckingUser,
                           [](app::FlowContext &) { return true; }));

    app::CandidateFlow candidateFlow;
    QVERIFY(candidateFlow.setAction(app::CandidateFlowSucceeded, app::CandidateFlowCheckingFace,
                                    [](app::FlowContext &) { return false; }));
}

void OrderFlowTest::dispatchResultDistinguishesRejectionFromActionFailure()
{
    app::OrderFlow flow;
    app::FlowContext ctx;
    int terminals = 0;
    flow.setTerminalHandler([&terminals](app::OrderFlowState) { ++terminals; });

    // 没有这条边：状态不动，终态钩子也不跑。
    QCOMPARE(flow.dispatch(app::OrderEvent::Completed, ctx), app::DispatchResult::Rejected);
    QCOMPARE(flow.state(), app::OrderFlowIdle);
    QCOMPARE(terminals, 0);

    // 动作失败：状态已经落到 Failed、终态钩子跑过一次，调用方可以据此换提示。
    bool called = false;
    QVERIFY(flow.setAction(app::OrderFlowIdle, app::OrderFlowCheckingUser,
                           [&called](app::FlowContext &) {
                               called = true;
                               return false;
                           }));
    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::ActionFailed);
    QCOMPARE(flow.state(), app::OrderFlowFailed);
    QCOMPARE(terminals, 1);
    QVERIFY(called);
}

void OrderFlowTest::terminalHandlerRunsOncePerFailure()
{
    app::OrderFlow flow;
    app::FlowContext ctx;
    QList<app::OrderFlowState> terminals;
    flow.setTerminalHandler([&terminals](app::OrderFlowState state) { terminals.append(state); });

    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowCheckingUser);
    QCOMPARE(flow.dispatch(app::OrderEvent::Failed, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::OrderFlowFailed);
    QCOMPARE(terminals, QList<app::OrderFlowState>{app::OrderFlowFailed});

    // 失败后迟到的回调再发 Failed 不应重复清理（否则统计会翻倍）。
    // 终态没有 Failed 出边，dispatch 返回 Rejected 而不是 Accepted。
    QCOMPARE(flow.dispatch(app::OrderEvent::Failed, ctx), app::DispatchResult::Rejected);
    QCOMPARE(terminals.size(), 1);

    // 新的一轮失败要再清理一次。
    QCOMPARE(flow.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::OrderEvent::Failed, ctx), app::DispatchResult::Accepted);
    QCOMPARE(terminals.size(), 2);
}

void OrderFlowTest::terminalHandlerCoversCancel()
{
    app::CandidateFlow flow;
    app::FlowContext ctx;
    QList<app::CandidateFlowState> terminals;
    flow.setTerminalHandler(
        [&terminals](app::CandidateFlowState state) { terminals.append(state); });

    QCOMPARE(flow.dispatch(app::CandidateEvent::Begin, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(app::CandidateEvent::Cancelled, ctx), app::DispatchResult::Accepted);
    QCOMPARE(flow.state(), app::CandidateFlowCancelled);
    QCOMPARE(terminals, QList<app::CandidateFlowState>{app::CandidateFlowCancelled});

    // 取消之后到达的失败事件不再清理。
    QCOMPARE(flow.dispatch(app::CandidateEvent::Failed, ctx), app::DispatchResult::Rejected);
    QCOMPARE(terminals.size(), 1);

    // 成功的终态不触发清理钩子。
    app::OrderFlow order;
    QList<app::OrderFlowState> orderTerminals;
    order.setTerminalHandler([&orderTerminals](app::OrderFlowState state) {
        orderTerminals.append(state);
    });
    QCOMPARE(order.dispatch(app::OrderEvent::Begin, ctx), app::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(order.dispatch(app::OrderEvent::Succeeded, ctx), app::DispatchResult::Accepted);
    }
    QCOMPARE(order.dispatch(app::OrderEvent::Completed, ctx), app::DispatchResult::Accepted);
    QCOMPARE(order.state(), app::OrderFlowSucceeded);
    QVERIFY(orderTerminals.isEmpty());
}

QTEST_APPLESS_MAIN(OrderFlowTest)

#include "tst_orderflow.moc"
