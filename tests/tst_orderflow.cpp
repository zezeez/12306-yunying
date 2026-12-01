#include <QtTest>

#include "core/orderflow/candidate_reply.h"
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
    void actionIsKeyedByTriggeringEvent();
    void acceptsCandidateQueuePolling();
    void candidateRetryKeepsWaitingQueue();
    void resetReturnsToIdle();
    void flowContextStoresTypedValues();
    void dispatchResultDistinguishesRejectionFromActionFailure();
    void setActionGuardAllowsTerminalReentry();
    void terminalHandlerRunsOncePerFailure();
    void terminalHandlerCoversCancel();
    void diffDateReplyTreatsEmptyResultAsNoTrains();
};

// 候补跨日期查询：某个日期没有任何候补车次时服务端仍返回 status=true，只是
// data.result 为空。这里返回 Failed 会把整轮候补打进失败终态，其他日期也一起结束。
void OrderFlowTest::diffDateReplyTreatsEmptyResultAsNoTrains()
{
    using core::orderflow::DiffDateVerdict;
    QCOMPARE(core::orderflow::judgeDiffDateReply(false, true, true), DiffDateVerdict::ServerFailed);
    QCOMPARE(core::orderflow::judgeDiffDateReply(false, false, false), DiffDateVerdict::ServerFailed);
    QCOMPARE(core::orderflow::judgeDiffDateReply(true, false, false), DiffDateVerdict::NoTrains);
    QCOMPARE(core::orderflow::judgeDiffDateReply(true, false, true), DiffDateVerdict::NoTrains);
    QCOMPARE(core::orderflow::judgeDiffDateReply(true, true, false), DiffDateVerdict::Malformed);
    QCOMPARE(core::orderflow::judgeDiffDateReply(true, true, true), DiffDateVerdict::HasTrains);
}

void OrderFlowTest::acceptsOrderLifecycle()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingUser);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSubmitting);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowInitializing);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingOrder);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingQueue);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowConfirming);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowWaitingQueue);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingResult);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Completed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::rejectsEventWithoutEdge()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::ReadyToConfirm, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowIdle);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::None, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowIdle);
}

void OrderFlowTest::takesBranchOnReadyToConfirm()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingOrder);

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::ReadyToConfirm, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowConfirming);
}

void OrderFlowTest::actionFailureFallsBackToFailed()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);

    bool called = false;
    QVERIFY(flow.setAction(core::orderflow::OrderFlowCheckingUser, core::orderflow::OrderFlowSubmitting,
                           [&called](core::orderflow::FlowContext &) {
                               called = true;
                               return false;
                           }));
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx),
             core::orderflow::DispatchResult::ActionFailedTerminated);
    QVERIFY(called);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowFailed);
}

void OrderFlowTest::actionReadsAndWritesContext()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;

    QVERIFY(flow.setAction(core::orderflow::OrderFlowCheckingUser, core::orderflow::OrderFlowSubmitting,
                           [](core::orderflow::FlowContext &context) {
                               context.setValue(core::orderflow::flowkeys::kToken,
                                                QStringLiteral("t-1"));
                               return true;
                           }));
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(ctx.value<QString>(core::orderflow::flowkeys::kToken), QStringLiteral("t-1"));
}

void OrderFlowTest::actionIsKeyedByTriggeringEvent()
{
    using namespace core::orderflow;
    OrderFlow flow;
    FlowContext ctx;

    int beginRuns = 0;
    int succeededRuns = 0;
    QVERIFY(flow.setAction(OrderFlowIdle, OrderEvent::Begin, OrderFlowCheckingUser,
                           [&beginRuns](FlowContext &) { ++beginRuns; return true; }));
    QVERIFY(flow.setAction(OrderFlowCheckingUser, OrderEvent::Succeeded, OrderFlowSubmitting,
                           [&succeededRuns](FlowContext &) { ++succeededRuns; return true; }));

    // 动作按 (from, event) 查找：Begin 只跑 Begin 的动作，Succeeded 只跑 Succeeded 的。
    QCOMPARE(flow.dispatch(OrderEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(beginRuns, 1);
    QCOMPARE(succeededRuns, 0);
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(beginRuns, 1);
    QCOMPARE(succeededRuns, 1);

    // 事件与目标状态对不上时必须拒绝，而不是悄悄挂到别的边上。
    QVERIFY(!flow.setAction(OrderFlowIdle, OrderEvent::Succeeded, OrderFlowCheckingUser,
                            [](FlowContext &) { return true; }));
    // 便捷重载仅在 from 到 to 唯一可达时成立；根本不存在的边一律拒绝。
    QVERIFY(!flow.setAction(OrderFlowIdle, OrderFlowSubmitting, [](FlowContext &) { return true; }));

    CandidateFlow candidate;
    FlowContext candidateContext;
    int confirmRuns = 0;
    QVERIFY(candidate.setAction(CandidateFlowIdle, CandidateEvent::Resume, CandidateFlowConfirming,
                                [&confirmRuns](FlowContext &) { ++confirmRuns; return true; }));
    QCOMPARE(candidate.dispatch(CandidateEvent::Resume, candidateContext), DispatchResult::Accepted);
    QCOMPARE(confirmRuns, 1);
    QCOMPARE(candidate.state(), CandidateFlowConfirming);
}

void OrderFlowTest::acceptsCandidateQueuePolling()
{
    core::orderflow::CandidateFlow flow;
    core::orderflow::FlowContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowCheckingQueue);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::DiffDateRequired, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowWaitingDiffDate);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowConfirming);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowWaitingQueue);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Completed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::candidateRetryKeepsWaitingQueue()
{
    core::orderflow::CandidateFlow flow;
    core::orderflow::FlowContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowWaitingQueue);

    int polls = 0;
    QVERIFY(flow.setAction(core::orderflow::CandidateFlowWaitingQueue, core::orderflow::CandidateFlowWaitingQueue,
                           [&polls](core::orderflow::FlowContext &) {
                               ++polls;
                               return true;
                           }));
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Retry, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Retry, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(polls, 2);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowWaitingQueue);
}

void OrderFlowTest::resetReturnsToIdle()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::CandidateFlow candidate;
    core::orderflow::FlowContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    }
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingResult);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Completed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSucceeded);
    QVERIFY(!flow.isActive());

    // 停止任务后复位：终态的 Succeeded 不能自己回到 Idle，必须靠 reset()。
    flow.reset();
    QCOMPARE(flow.state(), core::orderflow::OrderFlowIdle);
    QVERIFY(!flow.isActive());
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingUser);

    QCOMPARE(candidate.dispatch(core::orderflow::CandidateEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    candidate.reset();
    QCOMPARE(candidate.state(), core::orderflow::CandidateFlowIdle);
}

void OrderFlowTest::flowContextStoresTypedValues()
{
    core::orderflow::FlowContext ctx;
    QVERIFY(ctx.sessionId.isEmpty());
    QVERIFY(ctx.value<QString>(core::orderflow::flowkeys::kReserveNo).isEmpty());
    QCOMPARE(ctx.value<int>(QStringLiteral("missing"), 42), 42);

    ctx.sessionId = QStringLiteral("s-1");
    ctx.token = QStringLiteral("t-1");
    ctx.setValue(core::orderflow::flowkeys::kReserveNo, QStringLiteral("E123"));
    QCOMPARE(ctx.value<QString>(core::orderflow::flowkeys::kReserveNo), QStringLiteral("E123"));

    ctx.removeValue(core::orderflow::flowkeys::kReserveNo);
    QVERIFY(ctx.value<QString>(core::orderflow::flowkeys::kReserveNo).isEmpty());

    // clear() 只清 values：会话与令牌是这条流程的身份，跨状态必须保留。
    ctx.clear();
    QCOMPARE(ctx.sessionId, QStringLiteral("s-1"));
    QCOMPARE(ctx.token, QStringLiteral("t-1"));
    QVERIFY(ctx.values.isEmpty());
}

void OrderFlowTest::setActionGuardAllowsTerminalReentry()
{
    // Succeeded 没有 Failed 边，但它的入边是“开新一轮”：动作失败时状态留在
    // Succeeded，返回值必须是 ActionFailedNoTerminalEdge（不能谎称已收尾），
    // 所以这条边允许挂动作。
    core::orderflow::OrderFlow flow;
    QVERIFY(flow.setAction(core::orderflow::OrderFlowSucceeded, core::orderflow::OrderFlowCheckingUser,
                           [](core::orderflow::FlowContext &) { return false; }));

    // 运行期验证同一语义：先把流程推到 Succeeded，再 Begin 一次，
    // 动作失败不推进状态，也不会报成 Accepted。
    core::orderflow::FlowContext ctx;
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    }
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Completed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSucceeded);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx),
             core::orderflow::DispatchResult::ActionFailedNoTerminalEdge);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSucceeded);

    // 从 Succeeded 出发的普通边不存在，注册仍然被拒绝。
    QVERIFY(!flow.setAction(core::orderflow::OrderFlowSucceeded, core::orderflow::OrderFlowSubmitting,
                            [](core::orderflow::FlowContext &) { return true; }));
    // 有 err 边的状态仍可正常注册。
    QVERIFY(flow.setAction(core::orderflow::OrderFlowIdle, core::orderflow::OrderFlowCheckingUser,
                           [](core::orderflow::FlowContext &) { return true; }));

    core::orderflow::CandidateFlow candidateFlow;
    QVERIFY(candidateFlow.setAction(core::orderflow::CandidateFlowSucceeded, core::orderflow::CandidateFlowCheckingFace,
                                    [](core::orderflow::FlowContext &) { return false; }));
}

void OrderFlowTest::dispatchResultDistinguishesRejectionFromActionFailure()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;
    int terminals = 0;
    flow.setTerminalHandler([&terminals](core::orderflow::OrderFlowState) { ++terminals; });

    // 没有这条边：状态不动，终态钩子也不跑。
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Completed, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowIdle);
    QCOMPARE(terminals, 0);

    // 动作失败：状态已经落到 Failed、终态钩子跑过一次，调用方可以据此换提示。
    bool called = false;
    QVERIFY(flow.setAction(core::orderflow::OrderFlowIdle, core::orderflow::OrderFlowCheckingUser,
                           [&called](core::orderflow::FlowContext &) {
                               called = true;
                               return false;
                           }));
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::ActionFailedTerminated);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowFailed);
    QCOMPARE(terminals, 1);
    QVERIFY(called);
}

void OrderFlowTest::terminalHandlerRunsOncePerFailure()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;
    QList<core::orderflow::OrderFlowState> terminals;
    flow.setTerminalHandler([&terminals](core::orderflow::OrderFlowState state) { terminals.append(state); });

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingUser);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Failed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowFailed);
    QCOMPARE(terminals, QList<core::orderflow::OrderFlowState>{core::orderflow::OrderFlowFailed});

    // 失败后迟到的回调再发 Failed 不应重复清理（否则统计会翻倍）。
    // 终态没有 Failed 出边，dispatch 返回 Rejected 而不是 Accepted。
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Failed, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(terminals.size(), 1);

    // 新的一轮失败要再清理一次。
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Failed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(terminals.size(), 2);
}

void OrderFlowTest::terminalHandlerCoversCancel()
{
    core::orderflow::CandidateFlow flow;
    core::orderflow::FlowContext ctx;
    QList<core::orderflow::CandidateFlowState> terminals;
    flow.setTerminalHandler(
        [&terminals](core::orderflow::CandidateFlowState state) { terminals.append(state); });

    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Cancelled, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowCancelled);
    QCOMPARE(terminals, QList<core::orderflow::CandidateFlowState>{core::orderflow::CandidateFlowCancelled});

    // 取消之后到达的失败事件不再清理。
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Failed, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(terminals.size(), 1);

    // 成功的终态不触发清理钩子。
    core::orderflow::OrderFlow order;
    QList<core::orderflow::OrderFlowState> orderTerminals;
    order.setTerminalHandler([&orderTerminals](core::orderflow::OrderFlowState state) {
        orderTerminals.append(state);
    });
    QCOMPARE(order.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(order.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    }
    QCOMPARE(order.dispatch(core::orderflow::OrderEvent::Completed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(order.state(), core::orderflow::OrderFlowSucceeded);
    QVERIFY(orderTerminals.isEmpty());
}

QTEST_APPLESS_MAIN(OrderFlowTest)

#include "tst_orderflow.moc"
