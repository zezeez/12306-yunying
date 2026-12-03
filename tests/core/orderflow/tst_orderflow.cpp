#include <QtTest>

#include "core/orderflow/candidate_reply.h"
#include "core/orderflow/flow_epoch.h"
#include "core/orderflow/flow_strategy.h"
#include "core/orderflow/orderflow.h"
#include "core/orderflow/submit_command.h"

#include <memory>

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
    void submitCommandFrozenWhenIdle();
    void submitCommandDroppedWhenBusy();
    void secondBeginWhileCheckingUserIsRejected();
    void flowContextClearsSubmitCommand();
    void flowEpochsAreIndependent();
    void candidateStartKeepsOrderRepliesValid();
    void candidateStartDropsOwnStaleReplies();
    void stopAllInvalidatesBothEpochs();
    void stateMachineDerivesEntryAndRetryEdges();
    void strategyOwnsRetryBudget();
    void strategyExpectReadsStateMachine();
    void strategyDropsStaleReplies();
    void retryDelayGrowsAndCaps();
    void orderRetryKeepsCurrentState();
    void candidateRetryKeepsCurrentState();
    void submitAndConfirmHaveNoRetryEdge();
    void flowContextOwnsPerRoundScratch();
    void flowContextClearReplacesSubmitRuntimeButKeepsCandidate();
    void submitRuntimeRequiresCompleteTokens();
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

    // clear() 清本轮载荷（values / config / submitCommand）：
    // 会话与令牌是这条流程的身份，跨状态必须保留。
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

// 「查询结果 → 提交」命令：空闲时冻结一份快照，之后源文件被改写也影响不到它。
void OrderFlowTest::submitCommandFrozenWhenIdle()
{
    SubmitTicketDraft draft;
    draft.trainCode = QStringLiteral("G1");
    draft.passengerTicketInfo = QStringLiteral("ticket-1");
    draft.submitSeatType.append(qMakePair(QStringLiteral("张"), QChar('9')));

    const auto command = core::orderflow::freezeSubmitCommand(
        []() { return false; }, draft, QChar('9'), QStringLiteral("01A"), 1, 2, 3);
    QVERIFY(command.has_value());
    QCOMPARE(command->draft.trainCode, QStringLiteral("G1"));
    QCOMPARE(command->seats, QStringLiteral("01A"));
    QCOMPARE(command->bedLow, 1);
    QCOMPARE(command->bedMiddle, 2);
    QCOMPARE(command->bedHigh, 3);

    // 模拟下一份查询回包把共享草稿改掉：冻结的快照必须保持原值。
    draft.trainCode = QStringLiteral("G2");
    draft.passengerTicketInfo.clear();
    QCOMPARE(command->draft.trainCode, QStringLiteral("G1"));
    QCOMPARE(command->draft.passengerTicketInfo, QStringLiteral("ticket-1"));
}

// 流程在跑时整条命令丢弃：既不冻结新草稿，也不产生第二次 Begin。
void OrderFlowTest::submitCommandDroppedWhenBusy()
{
    SubmitTicketDraft draft;
    draft.trainCode = QStringLiteral("G1");
    const auto command = core::orderflow::freezeSubmitCommand(
        []() { return true; }, draft, QChar(), QString(), 0, 0, 0);
    QVERIFY(!command.has_value());
}

// 复现失效场景的根因：CheckingUser 没有 Begin 边，第二次提交会被状态机拒绝。
// 命令层必须在派发前挡住它，而不是等状态机拒绝后把流程卡死。
void OrderFlowTest::secondBeginWhileCheckingUserIsRejected()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::FlowContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingUser);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx),
             core::orderflow::DispatchResult::Rejected);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingUser);
    QVERIFY(flow.isActive());
}

void OrderFlowTest::flowContextClearsSubmitCommand()
{
    core::orderflow::FlowContext ctx;
    ctx.sessionId = QStringLiteral("s-1");
    core::orderflow::SubmitCommand command;
    command.draft.trainCode = QStringLiteral("G1");
    ctx.submitCommand = std::make_shared<const core::orderflow::SubmitCommand>(command);
    QVERIFY(ctx.submitCommand != nullptr);

    ctx.clear();
    QVERIFY(ctx.submitCommand == nullptr);
    // 身份属于流程本身，clear 只清本轮载荷，不把它抹掉。
    QCOMPARE(ctx.sessionId, QStringLiteral("s-1"));
}

// 每条流程各持一个 FlowEpoch 实例：订单启动不推进候补的代次。
void OrderFlowTest::flowEpochsAreIndependent()
{
    core::orderflow::FlowEpoch orderEpoch;
    core::orderflow::FlowEpoch candidateEpoch;
    const auto order0 = orderEpoch.value();
    const auto candidate0 = candidateEpoch.value();

    const auto order1 = orderEpoch.begin();
    QVERIFY(order1 != order0);
    QCOMPARE(candidateEpoch.value(), candidate0);
    QVERIFY(orderEpoch.isCurrent(order1));
    QVERIFY(!orderEpoch.isCurrent(order0));

    const auto candidate1 = candidateEpoch.begin();
    QVERIFY(candidate1 != candidate0);
    QCOMPARE(orderEpoch.value(), order1);
    QVERIFY(candidateEpoch.isCurrent(candidate1));
    QVERIFY(!candidateEpoch.isCurrent(candidate0));
}

// 复现已知项 3.5 的失效场景：订单在途轮询回包已捕获代次，此时迟到的查询结果
// 触发候选入口（推进候补代次）。订单回包必须仍然有效，不能被误判为过期。
void OrderFlowTest::candidateStartKeepsOrderRepliesValid()
{
    core::orderflow::FlowEpoch orderEpoch;
    core::orderflow::FlowEpoch candidateEpoch;
    const auto inFlightOrder = orderEpoch.begin();
    candidateEpoch.begin();
    QVERIFY(orderEpoch.isCurrent(inFlightOrder));
}

// 候补换代次仍要作废候补自己的迟到回包，否则上一轮排队查询会推进本轮状态机。
void OrderFlowTest::candidateStartDropsOwnStaleReplies()
{
    core::orderflow::FlowEpoch candidateEpoch;
    const auto staleCandidate = candidateEpoch.begin();
    candidateEpoch.begin();
    QVERIFY(!candidateEpoch.isCurrent(staleCandidate));
    QVERIFY(candidateEpoch.isCurrent(candidateEpoch.value()));
}

// 「取消全部」是唯一同时作废两条流程在途回包的显式动作。
void OrderFlowTest::stopAllInvalidatesBothEpochs()
{
    core::orderflow::FlowEpoch orderEpoch;
    core::orderflow::FlowEpoch candidateEpoch;
    const auto order = orderEpoch.begin();
    const auto candidate = candidateEpoch.begin();

    orderEpoch.invalidate();
    candidateEpoch.invalidate();
    QVERIFY(!orderEpoch.isCurrent(order));
    QVERIFY(!candidateEpoch.isCurrent(candidate));
    QVERIFY(orderEpoch.isCurrent(orderEpoch.value()));
    QVERIFY(candidateEpoch.isCurrent(candidateEpoch.value()));
}

// 入口与重试能力由状态机转移表推导，调用方不再维护白名单。
void OrderFlowTest::stateMachineDerivesEntryAndRetryEdges()
{
    using namespace core::orderflow;
    FlowContext ctx;
    OrderFlow order;
    QVERIFY(order.canBegin());
    QVERIFY(!order.canRetry());
    QVERIFY(order.dispatch(OrderEvent::Begin, ctx) == DispatchResult::Accepted);
    QCOMPARE(order.state(), OrderFlowCheckingUser);
    QVERIFY(!order.canBegin());
    QVERIFY(order.canRetry());

    CandidateFlow candidate;
    QVERIFY(candidate.canBegin());
    QVERIFY(candidate.canResume());
    QVERIFY(!candidate.canRetry());
    QVERIFY(candidate.dispatch(CandidateEvent::Begin, ctx) == DispatchResult::Accepted);
    QCOMPARE(candidate.state(), CandidateFlowCheckingFace);
    QVERIFY(!candidate.canBegin());
    QVERIFY(!candidate.canResume());
    QVERIFY(candidate.canRetry());
}

// 重试预算与退避参数属于策略对象，两条流程可以各自配置、互不影响。
void OrderFlowTest::strategyOwnsRetryBudget()
{
    using namespace core::orderflow;
    FlowStrategy order(QStringLiteral("order"));
    FlowStrategy candidate(QStringLiteral("candidate"));
    FlowContext orderCtx;
    FlowContext candidateCtx;

    QVERIFY(order.consumeRetryBudget(orderCtx, "step"));
    QVERIFY(order.consumeRetryBudget(orderCtx, "step"));
    QCOMPARE(order.currentAttempt(orderCtx, "step"), 2);
    QCOMPARE(candidate.currentAttempt(candidateCtx, "step"), 0);
    QVERIFY(order.consumeRetryBudget(orderCtx, "step"));
    QVERIFY(!order.consumeRetryBudget(orderCtx, "step"));
    QVERIFY(candidate.consumeRetryBudget(candidateCtx, "step"));

    candidate.retryPolicy().maxAttempts = 1;
    FlowContext fresh;
    QVERIFY(candidate.consumeRetryBudget(fresh, "x"));
    QVERIFY(!candidate.consumeRetryBudget(fresh, "x"));

    RetryPolicy custom;
    custom.baseDelayMs = 100;
    custom.maxDelayMs = 500;
    QCOMPARE(custom.delayMs(1), 100);
    QCOMPARE(custom.delayMs(2), 200);
    QCOMPARE(custom.delayMs(10), 500);
}

// 回包守卫从注入的状态机读取实际状态，而不是调用方传进来的布尔。
void OrderFlowTest::strategyExpectReadsStateMachine()
{
    using namespace core::orderflow;
    FlowStrategy strategy(QStringLiteral("order"));
    OrderFlow flow;
    FlowContext ctx;
    strategy.setStateProvider([&flow]() { return static_cast<int>(flow.state()); });

    QVERIFY(strategy.expect(OrderFlowIdle, "idle"));
    QVERIFY(flow.dispatch(OrderEvent::Begin, ctx) == DispatchResult::Accepted);
    QVERIFY(strategy.expect(OrderFlowCheckingUser, "checkUser"));
    QVERIFY(!strategy.expect(OrderFlowIdle, "idle"));
}

// 回包包装捕获策略对象自己的代次，换代次后旧回包被丢弃。
void OrderFlowTest::strategyDropsStaleReplies()
{
    using namespace core::orderflow;
    FlowStrategy strategy(QStringLiteral("order"));
    int calls = 0;
    auto handler = strategy.wrapReply<int>([&calls](int *value) { calls += *value; });
    int one = 1;
    int ten = 10;
    handler(&one);
    QCOMPARE(calls, 1);
    strategy.beginEpoch();
    handler(&ten);
    QCOMPARE(calls, 1);
}

void OrderFlowTest::retryDelayGrowsAndCaps()
{
    using namespace core::orderflow;
    QCOMPARE(flowretry::delayMs(1), flowretry::kBaseDelayMs);
    QCOMPARE(flowretry::delayMs(2), flowretry::kBaseDelayMs * 2);
    QCOMPARE(flowretry::delayMs(3), flowretry::kBaseDelayMs * 4);
    QCOMPARE(flowretry::delayMs(100), flowretry::kMaxDelayMs);
}

// 瞬时失败的重试必须留在原步骤：状态不变，动作每次都重新发该步请求。
void OrderFlowTest::orderRetryKeepsCurrentState()
{
    using namespace core::orderflow;
    OrderFlow flow;
    FlowContext ctx;
    int attempts = 0;
    QVERIFY(flow.setAction(OrderFlowCheckingUser, OrderEvent::Retry, OrderFlowCheckingUser,
                           [&attempts](FlowContext &) { ++attempts; return true; }));
    QCOMPARE(flow.dispatch(OrderEvent::Begin, ctx), DispatchResult::Accepted);

    for (int i = 1; i <= 3; ++i) {
        QCOMPARE(flow.dispatch(OrderEvent::Retry, ctx), DispatchResult::Accepted);
        QCOMPARE(flow.state(), OrderFlowCheckingUser);
        QCOMPARE(attempts, i);
    }
}

void OrderFlowTest::candidateRetryKeepsCurrentState()
{
    using namespace core::orderflow;
    CandidateFlow flow;
    FlowContext ctx;
    int attempts = 0;
    QVERIFY(flow.setAction(CandidateFlowCheckingQueue, CandidateEvent::Retry,
                           CandidateFlowCheckingQueue,
                           [&attempts](FlowContext &) { ++attempts; return true; }));
    QCOMPARE(flow.dispatch(CandidateEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowCheckingQueue);

    QCOMPARE(flow.dispatch(CandidateEvent::Retry, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowCheckingQueue);
    QCOMPARE(attempts, 1);
}

// 提交/确认已经写了服务端状态，超时重发可能重复下单：状态机根本不提供 Retry 边。
void OrderFlowTest::submitAndConfirmHaveNoRetryEdge()
{
    using namespace core::orderflow;
    OrderFlow flow;
    FlowContext ctx;
    QCOMPARE(flow.dispatch(OrderEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), OrderFlowSubmitting);

    QCOMPARE(flow.dispatch(OrderEvent::Retry, ctx), DispatchResult::Rejected);
    QCOMPARE(flow.state(), OrderFlowSubmitting);

    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), OrderFlowCheckingOrder);
    QCOMPARE(flow.dispatch(OrderEvent::ReadyToConfirm, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), OrderFlowConfirming);
    QCOMPARE(flow.dispatch(OrderEvent::Retry, ctx), DispatchResult::Rejected);
    QCOMPARE(flow.state(), OrderFlowConfirming);
}

// 每轮流程的暂存数据必须归 FlowContext，而不是跨流程共享的 SessionData：
// 订单 token 与候补累积数据分别放在各自上下文，互不覆盖。
void OrderFlowTest::flowContextOwnsPerRoundScratch()
{
    using namespace core::orderflow;
    FlowContext order;
    FlowContext candidate;

    order.submitRuntime.repeatSubmitToken = QStringLiteral("order-token");
    order.submitRuntime.purposeCodes = QStringLiteral("ADULT");
    candidate.candidateInfo.diffDateTrain.append(CandidateDateInfo{});

    QCOMPARE(order.submitRuntime.repeatSubmitToken, QStringLiteral("order-token"));
    QVERIFY(candidate.submitRuntime.repeatSubmitToken.isEmpty());
    QCOMPARE(candidate.candidateInfo.diffDateTrain.size(), 1);
    QVERIFY(order.candidateInfo.diffDateTrain.isEmpty());
}

// clear() 是订单 Begin 的整体替换：token 与提交命令一起作废；
// 但候补的 diffDateTrain 跨多次 candidateEntry 累积，clear() 不能动它——
// candidateEntry() 正是在 clear() 之后读它决定 Begin / Resume。
void OrderFlowTest::flowContextClearReplacesSubmitRuntimeButKeepsCandidate()
{
    using namespace core::orderflow;
    FlowContext ctx;
    ctx.submitRuntime.repeatSubmitToken = QStringLiteral("stale");
    ctx.submitRuntime.purposeCodes = QStringLiteral("ADULT");
    ctx.submitCommand = std::make_shared<const SubmitCommand>();
    ctx.candidateInfo.diffDateTrain.append(CandidateDateInfo{});

    ctx.clear();
    QVERIFY(ctx.submitRuntime.repeatSubmitToken.isEmpty());
    QVERIFY(ctx.submitRuntime.purposeCodes.isEmpty());
    QVERIFY(!ctx.submitCommand);
    QCOMPARE(ctx.candidateInfo.diffDateTrain.size(), 1);

    // 候补进终态时显式整轮丢弃，不清会污染下一轮 Resume 判定。
    ctx.clearCandidate();
    QVERIFY(ctx.candidateInfo.diffDateTrain.isEmpty());
}

void OrderFlowTest::submitRuntimeRequiresCompleteTokens()
{
    using namespace core::orderflow;
    SubmitRuntime rt;
    QVERIFY(!rt.hasRequiredTokens());
    rt.repeatSubmitToken = QStringLiteral("t");
    QVERIFY(!rt.hasRequiredTokens());
    rt.purposeCodes = QStringLiteral("ADULT");
    rt.trainLocation = QStringLiteral("loc");
    QVERIFY(!rt.hasRequiredTokens());
    rt.leftTicketStr = QStringLiteral("left");
    QVERIFY(rt.hasRequiredTokens());
    // key_check_isChange / isAsync 可缺省；缺任意一个必需 token 都不能放行。
    QVERIFY(rt.hasRequiredTokens());
}

QTEST_APPLESS_MAIN(OrderFlowTest)

#include "tst_orderflow.moc"
