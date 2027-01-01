#include <QtTest>

#include "core/orderflow/candidate_reply.h"
#include "core/orderflow/flow_epoch.h"
#include "core/orderflow/flow_machine.h"
#include "core/orderflow/flow_strategy.h"
#include "core/orderflow/orderflow.h"
#include "core/orderflow/round_state.h"
#include "core/orderflow/submit_command.h"

#include <memory>
#include <type_traits>
#include <vector>

// 假计时器验证 core 只能通过注入接口排期，不认识 QTimer。
class RecordingTimer : public core::orderflow::FlowTimer
{
public:
    void scheduleOneShot(int delayMs, std::function<void()> action) override
    {
        ++schedules;
        lastDelayMs = delayMs;
        m_action = std::move(action);
        m_active = true;
    }
    void startRepeating(int intervalMs, std::function<void()> action) override
    {
        ++starts;
        lastIntervalMs = intervalMs;
        m_action = std::move(action);
        m_active = true;
    }
    void stop() override { ++stops; m_active = false; }
    bool active() const override { return m_active; }
    void fire() { if (m_action) { m_action(); } }

    int schedules = 0;
    int starts = 0;
    int stops = 0;
    int lastDelayMs = -1;
    int lastIntervalMs = -1;

private:
    std::function<void()> m_action;
    bool m_active = false;
};

// 工厂返回独占所有权，但测试要保留观察句柄：用代理把调用转发到共享状态。
class ProxyTimer : public core::orderflow::FlowTimer
{
public:
    explicit ProxyTimer(std::shared_ptr<RecordingTimer> target)
        : m_target(std::move(target))
    {
    }
    void scheduleOneShot(int ms, std::function<void()> action) override
    {
        m_target->scheduleOneShot(ms, std::move(action));
    }
    void startRepeating(int ms, std::function<void()> action) override
    {
        m_target->startRepeating(ms, std::move(action));
    }
    void stop() override { m_target->stop(); }
    bool active() const override { return m_target->active(); }

private:
    std::shared_ptr<RecordingTimer> m_target;
};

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
    void terminalHandlerCarriesFailureCategory();
    void flowContextClearsFailureFacts();
    void candidateContextFreezesSelection();
    void diffDateReplyTreatsEmptyResultAsNoTrains();
    void submitCommandFrozenWhenIdle();
    void submitCommandDroppedWhenBusy();
    void whatsSelectFollowsRoundSelection();
    void secondBeginWhileCheckingUserIsRejected();
    void fastBeginGoesStraightToSubmitting();
    void flowContextClearsSubmitCommand();
    void flowEpochsAreIndependent();
    void candidateStartKeepsOrderRepliesValid();
    void candidateStartDropsOwnStaleReplies();
    void stopAllInvalidatesBothEpochs();
    void stateMachineDerivesEntryAndRetryEdges();
    void strategyOwnsRetryBudget();
    void strategyUsesInjectedTimer();
    void waitingQueueCompletedSkipsResultRound();
    void pollTimerStopsAfterFirstTick();
    void retrySchedulingKeepsSingleInFlightTimer();
    void strategyExpectReadsStateMachine();
    void strategyDropsStaleReplies();
    void retryDelayGrowsAndCaps();
    void orderRetryKeepsCurrentState();
    void candidateRetryKeepsCurrentState();
    void submitAndConfirmHaveNoRetryEdge();
    void orderContextOwnsOrderScratchOnly();
    void candidateContextKeepsDiffDateAcrossClear();
    void candidateContextClearDropsRoundScratch();
    void roundStateStartsEmpty();
    void roundStateIsRecreatedEachRound();
    void machineTemplateBehavesIdenticallyForBothFlows();
    void submitRuntimeRequiresCompleteTokens();
    void candidateEntryEventFollowsAvailableEdges();
    void waitingDiffDateCanRetryWithBudget();
    void waitingQueueCanReachTerminalState();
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
    core::orderflow::OrderContext ctx;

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
    core::orderflow::OrderContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::ReadyToConfirm, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowIdle);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::None, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowIdle);
}

// 快速提交入口：FastBegin 从四个入口状态直落 Submitting（跳过 CheckingUser），
// 且属于 entryEvents——成功终态重入开新一轮的动作注册必须被放行。
void OrderFlowTest::fastBeginGoesStraightToSubmitting()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::OrderContext ctx;
    bool submitRan = false;
    const auto action = [&submitRan](core::orderflow::OrderContext &) {
        submitRan = true;
        return true;
    };

    QVERIFY(flow.setAction(core::orderflow::OrderFlowIdle,
                           core::orderflow::OrderEvent::FastBegin,
                           core::orderflow::OrderFlowSubmitting, action));
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::FastBegin, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSubmitting);
    QVERIFY(submitRan);
    submitRan = false;

    // 失败终态重入：快速提交照样能开新一轮。
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Failed, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowFailed);
    QVERIFY(flow.setAction(core::orderflow::OrderFlowFailed,
                           core::orderflow::OrderEvent::FastBegin,
                           core::orderflow::OrderFlowSubmitting, action));
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::FastBegin, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSubmitting);
    QVERIFY(submitRan);
    submitRan = false;

    // 成功终态重入：entryEvents 含 FastBegin 时动作注册放行（Succeeded 无失败出边）。
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowInitializing);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingOrder);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowCheckingQueue);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowConfirming);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowWaitingQueue);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Completed, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSucceeded);
    QVERIFY(flow.setAction(core::orderflow::OrderFlowSucceeded,
                           core::orderflow::OrderEvent::FastBegin,
                           core::orderflow::OrderFlowSubmitting, action));
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::FastBegin, ctx),
             core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSubmitting);
    QVERIFY(submitRan);
}

void OrderFlowTest::takesBranchOnReadyToConfirm()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::OrderContext ctx;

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
    core::orderflow::OrderContext ctx;
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);

    bool called = false;
    QVERIFY(flow.setAction(core::orderflow::OrderFlowCheckingUser, core::orderflow::OrderFlowSubmitting,
                           [&called](core::orderflow::OrderContext &) {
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
    core::orderflow::OrderContext ctx;

    QVERIFY(flow.setAction(core::orderflow::OrderFlowCheckingUser, core::orderflow::OrderFlowSubmitting,
                           [](core::orderflow::OrderContext &context) {
                               context.setValue(core::orderflow::flowkeys::kReserveNo,
                                                QStringLiteral("t-1"));
                               return true;
                           }));
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(ctx.value<QString>(core::orderflow::flowkeys::kReserveNo), QStringLiteral("t-1"));
}

void OrderFlowTest::actionIsKeyedByTriggeringEvent()
{
    using namespace core::orderflow;
    OrderFlow flow;
    OrderContext ctx;

    int beginRuns = 0;
    int succeededRuns = 0;
    QVERIFY(flow.setAction(OrderFlowIdle, OrderEvent::Begin, OrderFlowCheckingUser,
                           [&beginRuns](OrderContext &) { ++beginRuns; return true; }));
    QVERIFY(flow.setAction(OrderFlowCheckingUser, OrderEvent::Succeeded, OrderFlowSubmitting,
                           [&succeededRuns](OrderContext &) { ++succeededRuns; return true; }));

    // 动作按 (from, event) 查找：Begin 只跑 Begin 的动作，Succeeded 只跑 Succeeded 的。
    QCOMPARE(flow.dispatch(OrderEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(beginRuns, 1);
    QCOMPARE(succeededRuns, 0);
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(beginRuns, 1);
    QCOMPARE(succeededRuns, 1);

    // 事件与目标状态对不上时必须拒绝，而不是悄悄挂到别的边上。
    QVERIFY(!flow.setAction(OrderFlowIdle, OrderEvent::Succeeded, OrderFlowCheckingUser,
                            [](OrderContext &) { return true; }));
    // 便捷重载仅在 from 到 to 唯一可达时成立；根本不存在的边一律拒绝。
    QVERIFY(!flow.setAction(OrderFlowIdle, OrderFlowConfirming, [](OrderContext &) { return true; }));
    // FastBegin 入口（快速提交）让 Idle→Submitting 唯一可达，便捷重载能解析出来。
    QVERIFY(flow.setAction(OrderFlowIdle, OrderFlowSubmitting, [](OrderContext &) { return true; }));

    CandidateFlow candidate;
    CandidateContext candidateContext;
    int confirmRuns = 0;
    QVERIFY(candidate.setAction(CandidateFlowIdle, CandidateEvent::Resume, CandidateFlowConfirming,
                                [&confirmRuns](CandidateContext &) { ++confirmRuns; return true; }));
    QCOMPARE(candidate.dispatch(CandidateEvent::Resume, candidateContext), DispatchResult::Accepted);
    QCOMPARE(confirmRuns, 1);
    QCOMPARE(candidate.state(), CandidateFlowConfirming);
}

void OrderFlowTest::acceptsCandidateQueuePolling()
{
    core::orderflow::CandidateFlow flow;
    core::orderflow::CandidateContext ctx;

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
    core::orderflow::CandidateContext ctx;

    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowWaitingQueue);

    int polls = 0;
    QVERIFY(flow.setAction(core::orderflow::CandidateFlowWaitingQueue, core::orderflow::CandidateFlowWaitingQueue,
                           [&polls](core::orderflow::CandidateContext &) {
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
    core::orderflow::OrderContext ctx;
    core::orderflow::CandidateContext candidateCtx;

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

    QCOMPARE(candidate.dispatch(core::orderflow::CandidateEvent::Begin, candidateCtx), core::orderflow::DispatchResult::Accepted);
    candidate.reset();
    QCOMPARE(candidate.state(), core::orderflow::CandidateFlowIdle);
}

void OrderFlowTest::flowContextStoresTypedValues()
{
    core::orderflow::FlowContext ctx;
    QVERIFY(ctx.value<QString>(core::orderflow::flowkeys::kReserveNo).isEmpty());
    QCOMPARE(ctx.value<int>(QStringLiteral("missing"), 42), 42);

    ctx.setValue(core::orderflow::flowkeys::kReserveNo, QStringLiteral("E123"));
    QCOMPARE(ctx.value<QString>(core::orderflow::flowkeys::kReserveNo), QStringLiteral("E123"));

    ctx.removeValue(core::orderflow::flowkeys::kReserveNo);
    QVERIFY(ctx.value<QString>(core::orderflow::flowkeys::kReserveNo).isEmpty());

    // clear() 清本轮载荷（values / config）：流程身份与令牌都不挂在这里，
    // 上一轮的残留不能漏进下一轮。
    ctx.clear();
    QVERIFY(ctx.values.isEmpty());
}

void OrderFlowTest::setActionGuardAllowsTerminalReentry()
{
    // Succeeded 没有 Failed 边，但它的入边是“开新一轮”：动作失败时状态留在
    // Succeeded，返回值必须是 ActionFailedNoTerminalEdge（不能谎称已收尾），
    // 所以这条边允许挂动作。
    core::orderflow::OrderFlow flow;
    QVERIFY(flow.setAction(core::orderflow::OrderFlowSucceeded, core::orderflow::OrderFlowCheckingUser,
                           [](core::orderflow::OrderContext &) { return false; }));

    // 运行期验证同一语义：先把流程推到 Succeeded，再 Begin 一次，
    // 动作失败不推进状态，也不会报成 Accepted。
    core::orderflow::OrderContext ctx;
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Succeeded, ctx), core::orderflow::DispatchResult::Accepted);
    }
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Completed, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSucceeded);
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Begin, ctx),
             core::orderflow::DispatchResult::ActionFailedNoTerminalEdge);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowSucceeded);

    // 从 Succeeded 出发、不是入口目标的边不存在，注册仍然被拒绝
    // （入口边 Begin→CheckingUser、FastBegin→Submitting 都允许挂动作）。
    QVERIFY(!flow.setAction(core::orderflow::OrderFlowSucceeded, core::orderflow::OrderFlowConfirming,
                            [](core::orderflow::OrderContext &) { return true; }));
    // 有 err 边的状态仍可正常注册。
    QVERIFY(flow.setAction(core::orderflow::OrderFlowIdle, core::orderflow::OrderFlowCheckingUser,
                           [](core::orderflow::OrderContext &) { return true; }));

    core::orderflow::CandidateFlow candidateFlow;
    QVERIFY(candidateFlow.setAction(core::orderflow::CandidateFlowSucceeded,
                                    core::orderflow::CandidateFlowCheckingFace,
                                    [](core::orderflow::CandidateContext &) { return false; }));
    // 候补的成功终态有两条入口（Begin/Resume），两条入边都允许挂动作。
    QVERIFY(candidateFlow.setAction(core::orderflow::CandidateFlowSucceeded,
                                    core::orderflow::CandidateFlowConfirming,
                                    [](core::orderflow::CandidateContext &) { return false; }));
}

void OrderFlowTest::dispatchResultDistinguishesRejectionFromActionFailure()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::OrderContext ctx;
    int terminals = 0;
    flow.setTerminalHandler([&terminals](core::orderflow::OrderFlowState, core::FailureCategory) {
        ++terminals;
    });

    // 没有这条边：状态不动，终态钩子也不跑。
    QCOMPARE(flow.dispatch(core::orderflow::OrderEvent::Completed, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(flow.state(), core::orderflow::OrderFlowIdle);
    QCOMPARE(terminals, 0);

    // 动作失败：状态已经落到 Failed、终态钩子跑过一次，调用方可以据此换提示。
    bool called = false;
    QVERIFY(flow.setAction(core::orderflow::OrderFlowIdle, core::orderflow::OrderFlowCheckingUser,
                           [&called](core::orderflow::OrderContext &) {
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
    core::orderflow::OrderContext ctx;
    QList<core::orderflow::OrderFlowState> terminals;
    flow.setTerminalHandler([&terminals](core::orderflow::OrderFlowState state, core::FailureCategory) {
        terminals.append(state);
    });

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
    core::orderflow::CandidateContext ctx;
    QList<core::orderflow::CandidateFlowState> terminals;
    flow.setTerminalHandler(
        [&terminals](core::orderflow::CandidateFlowState state, core::FailureCategory) {
            terminals.append(state);
        });

    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Begin, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Cancelled, ctx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(flow.state(), core::orderflow::CandidateFlowCancelled);
    QCOMPARE(terminals, QList<core::orderflow::CandidateFlowState>{core::orderflow::CandidateFlowCancelled});

    // 取消之后到达的失败事件不再清理。
    QCOMPARE(flow.dispatch(core::orderflow::CandidateEvent::Failed, ctx), core::orderflow::DispatchResult::Rejected);
    QCOMPARE(terminals.size(), 1);

    // 成功的终态不触发清理钩子。
    core::orderflow::OrderFlow order;
    core::orderflow::OrderContext orderCtx;
    QList<core::orderflow::OrderFlowState> orderTerminals;
    order.setTerminalHandler([&orderTerminals](core::orderflow::OrderFlowState state, core::FailureCategory) {
        orderTerminals.append(state);
    });
    QCOMPARE(order.dispatch(core::orderflow::OrderEvent::Begin, orderCtx), core::orderflow::DispatchResult::Accepted);
    for (int step = 0; step < 7; ++step) {
        QCOMPARE(order.dispatch(core::orderflow::OrderEvent::Succeeded, orderCtx), core::orderflow::DispatchResult::Accepted);
    }
    QCOMPARE(order.dispatch(core::orderflow::OrderEvent::Completed, orderCtx), core::orderflow::DispatchResult::Accepted);
    QCOMPARE(order.state(), core::orderflow::OrderFlowSucceeded);
    QVERIFY(orderTerminals.isEmpty());
}

// 终态钩子必须把「为什么失败」一起带出去：失败事实只有这一个出口，
// 界面据此判断停不停抓票，不再靠解析失败文案。
void OrderFlowTest::terminalHandlerCarriesFailureCategory()
{
    using namespace core::orderflow;
    OrderFlow flow;
    OrderContext ctx;
    QList<core::FailureCategory> categories;
    flow.setTerminalHandler([&categories](OrderFlowState, core::FailureCategory category) {
        categories.append(category);
    });

    ctx.failureCategory = core::FailureCategory::BusinessRejected;
    ctx.failureDetail = QStringLiteral("排队人数超过余票");
    QCOMPARE(flow.dispatch(OrderEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(OrderEvent::Failed, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), OrderFlowFailed);
    QCOMPARE(categories.size(), 1);
    QCOMPARE(categories.first(), core::FailureCategory::BusinessRejected);

    // 取消不是失败：类别必须是 None，界面不会把用户主动停止当成失败。
    CandidateFlow candidate;
    CandidateContext candidateCtx;
    QList<core::FailureCategory> candidateCategories;
    candidate.setTerminalHandler(
        [&candidateCategories](CandidateFlowState, core::FailureCategory category) {
            candidateCategories.append(category);
        });
    candidateCtx.failureCategory = core::FailureCategory::Transient;
    QCOMPARE(candidate.dispatch(CandidateEvent::Begin, candidateCtx), DispatchResult::Accepted);
    QCOMPARE(candidate.dispatch(CandidateEvent::Cancelled, candidateCtx), DispatchResult::Accepted);
    QCOMPARE(candidateCategories.size(), 1);
    QCOMPARE(candidateCategories.first(), core::FailureCategory::None);
}

// 失败事实属于「上一轮」：clear() 必须一起抹掉，
// 否则下一轮的终态会把上一轮的失败类别当成自己的原因报出去。
void OrderFlowTest::flowContextClearsFailureFacts()
{
    using namespace core::orderflow;
    OrderContext ctx;
    ctx.failureCategory = core::FailureCategory::SessionExpired;
    ctx.failureDetail = QStringLiteral("登录态失效");

    ctx.clear();
    QCOMPARE(ctx.failureCategory, core::FailureCategory::None);
    QVERIFY(ctx.failureDetail.isEmpty());
}

// 候补的选择快照冻结在上下文里：流程期间只读这一份，
// 界面再改选择也不影响本轮；结束一轮时整份丢弃。
void OrderFlowTest::candidateContextFreezesSelection()
{
    using namespace core::orderflow;
    CandidateContext ctx;
    ctx.selection.passengerNames = QStringList{QStringLiteral("乘客甲")};
    ctx.selection.candidateSeatTypes = QStringList{QStringLiteral("二等座")};
    ctx.selection.candidateTrains.insert(core::TrainIdentifyKey(
        QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥")));

    // clear() 不动选择：它随这一轮候补从头到尾有效。
    ctx.clear();
    QCOMPARE(ctx.selection.passengerNames.size(), 1);
    QCOMPARE(ctx.selection.candidateSeatTypes.size(), 1);
    QCOMPARE(ctx.selection.candidateTrains.size(), 1);

    ctx.clearCandidate();
    QVERIFY(ctx.selection.passengerNames.isEmpty());
    QVERIFY(ctx.selection.candidateSeatTypes.isEmpty());
    QVERIFY(ctx.selection.candidateTrains.isEmpty());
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
    if (!command.has_value()) {
        return;
    }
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

// whatsSelect（12306 的「本轮选了乘车人」标记）必须反映本轮真实选择。
//
// 失效场景：这个值读 GrabTicketSetting 里两个从不写入的死字段，于是"账号里有
// 受让人"时恒为 false，下单参数与真实选择无关。现在由本轮冻结的命令回答：
// 提交串里有乘车人才算选了乘车人；命令被冻结后也不会被下一份回包改掉。
void OrderFlowTest::whatsSelectFollowsRoundSelection()
{
    core::orderflow::SubmitCommand empty;
    QVERIFY(!empty.whatsSelect());

    core::orderflow::SubmitCommand command;
    command.draft.submitSeatType.append(qMakePair(QStringLiteral("张三"), QChar('O')));
    command.draft.submitSeatType.append(qMakePair(QStringLiteral("李四"), QChar('O')));
    QVERIFY(command.whatsSelect());
}

// 复现失效场景的根因：CheckingUser 没有 Begin 边，第二次提交会被状态机拒绝。
// 命令层必须在派发前挡住它，而不是等状态机拒绝后把流程卡死。
void OrderFlowTest::secondBeginWhileCheckingUserIsRejected()
{
    core::orderflow::OrderFlow flow;
    core::orderflow::OrderContext ctx;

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
    core::orderflow::OrderContext ctx;
    core::orderflow::SubmitCommand command;
    command.draft.trainCode = QStringLiteral("G1");
    ctx.submitCommand = std::make_shared<const core::orderflow::SubmitCommand>(command);
    QVERIFY(ctx.submitCommand != nullptr);
    ctx.submitRuntime.repeatSubmitToken = QStringLiteral("t-1");

    ctx.clear();
    QVERIFY(ctx.submitCommand == nullptr);
    // 服务端凭据也是本轮产物，clear 一起抹掉，不留给下一轮。
    QVERIFY(ctx.submitRuntime.repeatSubmitToken.isEmpty());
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
    OrderContext ctx;
    OrderFlow order;
    QVERIFY(order.canBegin());
    QVERIFY(!order.canRetry());
    QVERIFY(order.dispatch(OrderEvent::Begin, ctx) == DispatchResult::Accepted);
    QCOMPARE(order.state(), OrderFlowCheckingUser);
    QVERIFY(!order.canBegin());
    QVERIFY(order.canRetry());

    CandidateContext candidateCtx;
    CandidateFlow candidate;
    QVERIFY(candidate.canBegin());
    QVERIFY(candidate.canResume());
    QVERIFY(!candidate.canRetry());
    QVERIFY(candidate.dispatch(CandidateEvent::Begin, candidateCtx) == DispatchResult::Accepted);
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

// core 层不创建 QTimer，排期/停止都走注入的 FlowTimer 接口。
void OrderFlowTest::strategyUsesInjectedTimer()
{
    using namespace core::orderflow;
    auto retryTimer = std::make_shared<RecordingTimer>();
    auto pollTimer = std::make_shared<RecordingTimer>();
    int created = 0;
    FlowStrategy strategy(QStringLiteral("order"), [&]() -> std::unique_ptr<FlowTimer> {
        // 前两个实例分别给 retry 与 poll；后续若重建也能继续给。
        ++created;
        if (created == 1) {
            return std::unique_ptr<FlowTimer>(new ProxyTimer(retryTimer));
        }
        return std::unique_ptr<FlowTimer>(new ProxyTimer(pollTimer));
    });

    strategy.scheduleRetry(250, []() {});
    QCOMPARE(retryTimer->schedules, 1);
    QCOMPARE(retryTimer->lastDelayMs, 250);
    QVERIFY(strategy.hasPendingRetry());

    strategy.stopRetry();
    QCOMPARE(retryTimer->stops, 1);
    QVERIFY(!strategy.hasPendingRetry());

    strategy.startPollTimer(1000, []() {});
    QCOMPARE(pollTimer->starts, 1);
    QCOMPARE(pollTimer->lastIntervalMs, 1000);
    QVERIFY(strategy.hasPollTimer());

    strategy.stopPollTimer();
    QCOMPARE(pollTimer->stops, 1);
    QVERIFY(!strategy.hasPollTimer());
}

// waitTime==-1 已确认出票并拿到 orderId 时直接 Completed→成功终态，
// 不再串行等只用于日志/对账的 resultOrderForDcQueue 空回执。
void OrderFlowTest::waitingQueueCompletedSkipsResultRound()
{
    using namespace core::orderflow;
    OrderFlow flow;
    OrderContext ctx;
    QCOMPARE(flow.dispatch(OrderEvent::Begin, ctx), DispatchResult::Accepted);       // CheckingUser
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted);   // Submitting
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted); // Initializing
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted); // CheckingOrder
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted); // CheckingQueue
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted); // Confirming
    QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted); // WaitingQueue
    QCOMPARE(flow.state(), OrderFlowWaitingQueue);
    QCOMPARE(flow.dispatch(OrderEvent::Completed, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), OrderFlowSucceeded);
    QVERIFY(!flow.isActive());
}

// 排队轮询表在首拍触发后立即停表，等回包再重排（回包驱动单飞）。
void OrderFlowTest::pollTimerStopsAfterFirstTick()
{
    using namespace core::orderflow;
    auto pollTimer = std::make_shared<RecordingTimer>();
    int created = 0;
    FlowStrategy strategy(QStringLiteral("order"), [&]() -> std::unique_ptr<FlowTimer> {
        ++created;
        return std::unique_ptr<FlowTimer>(new ProxyTimer(pollTimer));
    });
    int ticks = 0;
    strategy.startPollTimer(1000, [&]() { ++ticks; });
    QCOMPARE(pollTimer->starts, 1);
    pollTimer->fire();
    QCOMPARE(ticks, 1);
    QCOMPARE(pollTimer->stops, 1);
    QVERIFY(!strategy.hasPollTimer());
}

// 瞬时失败进入重试时，同一阶段只能留一个在途计时器。
// 第二次排期必须撤掉第一次的重试表；失败分流还会先撤掉轮询表（由门禁锁定），
// 避免 status==-1 / data.isEmpty() 这类分支出现双计时器并跑。
void OrderFlowTest::retrySchedulingKeepsSingleInFlightTimer()
{
    using namespace core::orderflow;
    std::vector<std::shared_ptr<RecordingTimer>> timers;
    FlowStrategy strategy(QStringLiteral("candidate"), [&]() -> std::unique_ptr<FlowTimer> {
        auto timer = std::make_shared<RecordingTimer>();
        timers.push_back(timer);
        return std::unique_ptr<FlowTimer>(new ProxyTimer(timer));
    });

    strategy.scheduleRetry(100, []() {});
    strategy.scheduleRetry(250, []() {});
    QCOMPARE(timers.size(), std::size_t(2));
    QCOMPARE(timers[0]->stops, 1);
    QVERIFY(!timers[0]->active());
    QVERIFY(timers[1]->active());
    QVERIFY(strategy.hasPendingRetry());

    // 模拟失败分流先停轮询、再排重试：最终只有重试表在途。
    strategy.startPollTimer(1000, []() {});
    QCOMPARE(timers.size(), std::size_t(3));
    strategy.stopPollTimer();
    strategy.scheduleRetry(300, []() {});
    QVERIFY(!strategy.hasPollTimer());
    QVERIFY(strategy.hasPendingRetry());
    QVERIFY(!timers[2]->active());
}

// 回包守卫从注入的状态机读取实际状态，而不是调用方传进来的布尔。
void OrderFlowTest::strategyExpectReadsStateMachine()
{
    using namespace core::orderflow;
    FlowStrategy strategy(QStringLiteral("order"));
    OrderFlow flow;
    OrderContext ctx;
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

// 退避算法只有一份实现（RetryPolicy::delayMs），参数由策略自己给出。
void OrderFlowTest::retryDelayGrowsAndCaps()
{
    using namespace core::orderflow;
    const RetryPolicy policy;
    QCOMPARE(policy.delayMs(1), flowretry::kBaseDelayMs);
    QCOMPARE(policy.delayMs(2), flowretry::kBaseDelayMs * 2);
    QCOMPARE(policy.delayMs(3), flowretry::kBaseDelayMs * 4);
    QCOMPARE(policy.delayMs(100), flowretry::kMaxDelayMs);
}

// 瞬时失败的重试必须留在原步骤：状态不变，动作每次都重新发该步请求。
void OrderFlowTest::orderRetryKeepsCurrentState()
{
    using namespace core::orderflow;
    OrderFlow flow;
    OrderContext ctx;
    int attempts = 0;
    QVERIFY(flow.setAction(OrderFlowCheckingUser, OrderEvent::Retry, OrderFlowCheckingUser,
                           [&attempts](OrderContext &) { ++attempts; return true; }));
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
    CandidateContext ctx;
    int attempts = 0;
    QVERIFY(flow.setAction(CandidateFlowCheckingQueue, CandidateEvent::Retry,
                           CandidateFlowCheckingQueue,
                           [&attempts](CandidateContext &) { ++attempts; return true; }));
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
    OrderContext ctx;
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

// 每轮流程的暂存数据必须归各自的上下文，而不是跨流程共享的 SessionData：
// 订单 token 与候补累积数据分别放在各自上下文，互不覆盖。
void OrderFlowTest::orderContextOwnsOrderScratchOnly()
{
    using namespace core::orderflow;
    OrderContext order;
    CandidateContext candidate;

    order.submitRuntime.repeatSubmitToken = QStringLiteral("order-token");
    order.submitRuntime.purposeCodes = QStringLiteral("ADULT");
    candidate.candidateInfo.diffDateTrain.append(CandidateDateInfo{});

    QCOMPARE(order.submitRuntime.repeatSubmitToken, QStringLiteral("order-token"));
    QCOMPARE(candidate.candidateInfo.diffDateTrain.size(), 1);

    // 类型上的隔离：候补上下文根本没有订单凭据这一份数据，订单动作也拿不到
    // 候补的累积车次。这条约束由编译器保证，不需要运行期断言。
    static_assert(!std::is_same<OrderContext, CandidateContext>::value,
                  "订单与候补必须用各自独立的上下文类型");
    static_assert(!std::is_base_of<OrderContext, CandidateContext>::value,
                  "候补上下文不得继承订单上下文");
    static_assert(std::is_base_of<FlowContext, OrderContext>::value, "订单上下文派生自 FlowContext");
    static_assert(std::is_base_of<FlowContext, CandidateContext>::value,
                  "候补上下文派生自 FlowContext");
}

// clear() 是订单 Begin 的整体替换：token 与提交命令一起作废。
void OrderFlowTest::candidateContextKeepsDiffDateAcrossClear()
{
    using namespace core::orderflow;
    OrderContext ctx;
    ctx.submitRuntime.repeatSubmitToken = QStringLiteral("stale");
    ctx.submitRuntime.purposeCodes = QStringLiteral("ADULT");
    ctx.submitCommand = std::make_shared<const SubmitCommand>();

    ctx.clear();
    QVERIFY(ctx.submitRuntime.repeatSubmitToken.isEmpty());
    QVERIFY(ctx.submitRuntime.purposeCodes.isEmpty());
    QVERIFY(!ctx.submitCommand);
}

// 候补的 clear() 不动 diffDateTrain：它跨多次 candidateEntry 累积，
// candidateEntry() 正是在 clear() 之后读它决定 Begin / Resume。
void OrderFlowTest::candidateContextClearDropsRoundScratch()
{
    using namespace core::orderflow;
    CandidateContext ctx;
    ctx.candidateInfo.diffDateTrain.append(CandidateDateInfo{});

    ctx.clear();
    QCOMPARE(ctx.candidateInfo.diffDateTrain.size(), 1);

    // 候补进终态时显式整轮丢弃，不清会污染下一轮 Resume 判定。
    ctx.clearCandidate();
    QVERIFY(ctx.candidateInfo.diffDateTrain.isEmpty());
}

// 轮次内状态的结构体初始即空：不带任何上一轮的残留。
void OrderFlowTest::roundStateStartsEmpty()
{
    core::orderflow::OrderRoundState order;
    QCOMPARE(order.waitTime, 0);
    QCOMPARE(order.nextRequestOrderStatusTime, 0);
    QVERIFY(order.waitOrderInfo.isEmpty());
    QVERIFY(!order.canChooseSeats);
    QVERIFY(!order.canChooseBeds);
    QVERIFY(!order.isCanChooseMid);
    QVERIFY(order.chooseSeat.isEmpty());

    core::orderflow::CandidateRoundState candidate;
    QVERIFY(candidate.pendingCandidateDates.isEmpty());
    QCOMPARE(candidate.endMinutesOverride, -1);
}

// 每开一轮就换一份新的轮次暂存：上一轮写进去的值不会漏到下一轮。
void OrderFlowTest::roundStateIsRecreatedEachRound()
{
    core::orderflow::OrderRoundState first;
    first.waitTime = 42;
    first.chooseSeat = QStringLiteral("01A");

    core::orderflow::OrderRoundState second;
    QCOMPARE(second.waitTime, 0);
    QVERIFY(second.chooseSeat.isEmpty());
}

// 一台 FlowMachine 模板驱动两套枚举：订单与候补的机器行为完全一致，
// 差别只来自各自的策略、转移表与动作。
void OrderFlowTest::machineTemplateBehavesIdenticallyForBothFlows()
{
    using namespace core::orderflow;

    // 同样的「动作失败 → 落到失败终态 → 终态钩子跑一次」在两套枚举上都成立。
    OrderFlow order;
    OrderContext orderCtx;
    int orderTerminals = 0;
    order.setTerminalHandler([&orderTerminals](OrderFlowState, core::FailureCategory) {
        ++orderTerminals;
    });
    QVERIFY(order.setAction(OrderFlowIdle, OrderEvent::Begin, OrderFlowCheckingUser,
                            [](OrderContext &) { return false; }));
    QCOMPARE(order.dispatch(OrderEvent::Begin, orderCtx), DispatchResult::ActionFailedTerminated);
    QCOMPARE(order.state(), OrderFlowFailed);
    QCOMPARE(orderTerminals, 1);

    CandidateFlow candidate;
    CandidateContext candidateCtx;
    int candidateTerminals = 0;
    candidate.setTerminalHandler([&candidateTerminals](CandidateFlowState, core::FailureCategory) {
        ++candidateTerminals;
    });
    QVERIFY(candidate.setAction(CandidateFlowIdle, CandidateEvent::Begin, CandidateFlowCheckingFace,
                                [](CandidateContext &) { return false; }));
    QCOMPARE(candidate.dispatch(CandidateEvent::Begin, candidateCtx), DispatchResult::ActionFailedTerminated);
    QCOMPARE(candidate.state(), CandidateFlowFailed);
    QCOMPARE(candidateTerminals, 1);

    // 「没有这条边就拒绝」也一致。
    QCOMPARE(order.dispatch(OrderEvent::Completed, orderCtx), DispatchResult::Rejected);
    QCOMPARE(candidate.dispatch(CandidateEvent::Completed, candidateCtx), DispatchResult::Rejected);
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

// 候补入口派哪个事件，由状态机的可用边决定。
//
// 缺陷形态：WaitingDiffDate 只有 Begin 边，入口却按"有没有改签日期数据"选事件。
// 在这个状态里数据必然非空，于是永远选 Resume，被状态机拒掉，
// 流程就永久停在 WaitingDiffDate（跨日期候补再也推不动）。
void OrderFlowTest::candidateEntryEventFollowsAvailableEdges()
{
    using namespace core::orderflow;
    CandidateContext ctx;
    CandidateFlow flow;

    // Idle：两条边都在。有改签数据就直接确认，没有就从头开始。
    QCOMPARE(flow.entryEvent(false), CandidateEvent::Begin);
    QCOMPARE(flow.entryEvent(true), CandidateEvent::Resume);

    // 走到 WaitingDiffDate：这里只有 Begin 边。
    QCOMPARE(flow.dispatch(CandidateEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowCheckingQueue);
    QCOMPARE(flow.dispatch(CandidateEvent::DiffDateRequired, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowWaitingDiffDate);

    // 有改签日期数据时也必须选 Begin（而不是会被拒的 Resume）。
    QCOMPARE(flow.entryEvent(true), CandidateEvent::Begin);
    QCOMPARE(flow.dispatch(flow.entryEvent(true), ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowCheckingFace);

    // 中间状态没有入口边：一个事件都不给。
    CandidateFlow mid;
    QCOMPARE(mid.dispatch(CandidateEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(mid.entryEvent(false), CandidateEvent::None);
    QCOMPARE(mid.entryEvent(true), CandidateEvent::None);
}

// 等待队列必须能走到终态。
// 回包失败时控制器要把 Failed 事件交回状态机；状态机接得住它，
// 流程才会离开 WaitingQueue（否则 isBusy 恒真，计时器一直发请求，
// 用户也没法再启动一轮）。
void OrderFlowTest::waitingQueueCanReachTerminalState()
{
    using namespace core::orderflow;
    OrderContext ctx;
    OrderFlow flow;
    int terminalCount = 0;
    flow.setTerminalHandler([&terminalCount](OrderFlowState, core::FailureCategory) { ++terminalCount; });

    QCOMPARE(flow.dispatch(OrderEvent::Begin, ctx), DispatchResult::Accepted);
    for (int step = 0; step < 6; ++step) {
        QCOMPARE(flow.dispatch(OrderEvent::Succeeded, ctx), DispatchResult::Accepted);
    }
    QCOMPARE(flow.state(), OrderFlowWaitingQueue);
    QVERIFY(flow.isActive());

    QCOMPARE(flow.dispatch(OrderEvent::Failed, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), OrderFlowFailed);
    QCOMPARE(terminalCount, 1);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::waitingDiffDateCanRetryWithBudget()
{
    using namespace core::orderflow;
    CandidateContext ctx;
    CandidateFlow flow;
    QCOMPARE(flow.dispatch(CandidateEvent::Begin, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowCheckingQueue);
    QCOMPARE(flow.dispatch(CandidateEvent::DiffDateRequired, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowWaitingDiffDate);
    QVERIFY(flow.canRetry());
    QCOMPARE(flow.dispatch(CandidateEvent::Retry, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowWaitingDiffDate);
    QCOMPARE(flow.dispatch(CandidateEvent::Succeeded, ctx), DispatchResult::Accepted);
    QCOMPARE(flow.state(), CandidateFlowConfirming);
}

QTEST_APPLESS_MAIN(OrderFlowTest)

#include "tst_orderflow.moc"
