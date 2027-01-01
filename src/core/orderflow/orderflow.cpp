#include "core/orderflow/orderflow.h"

#include <utility>

namespace core::orderflow {

int RetryPolicy::delayMs(int attempt) const
{
    if (attempt <= 1 || baseDelayMs <= 0) {
        return baseDelayMs;
    }
    // 二分退避；上限保证用户不会无限等待。移位前先按 maxDelayMs 收口，
    // 避免大 attempt 造成溢出。
    const int shift = attempt - 1;
    if (shift >= 31) {
        return maxDelayMs;
    }
    const long long target = static_cast<long long>(baseDelayMs) << shift;
    return target >= maxDelayMs ? maxDelayMs : static_cast<int>(target);
}

namespace {

FlowPolicy<OrderFlowState, OrderEvent> orderPolicy()
{
    FlowPolicy<OrderFlowState, OrderEvent> policy;
    policy.domain = QStringLiteral("order");
    policy.idleState = OrderFlowIdle;
    policy.succeededState = OrderFlowSucceeded;
    policy.failedState = OrderFlowFailed;
    policy.cancelledState = OrderFlowCancelled;
    policy.noneEvent = OrderEvent::None;
    policy.failedEvent = OrderEvent::Failed;
    policy.beginEvent = OrderEvent::Begin;
    policy.retryEvent = OrderEvent::Retry;
    // 订单的「开新一轮」有两条入口：Begin 先校验登录，FastBegin（快速提交）
    // 直接提交订单；与候补的 Begin/Resume 双入口同一模式。
    policy.entryEvents = {OrderEvent::Begin, OrderEvent::FastBegin};
    return policy;
}

FlowPolicy<CandidateFlowState, CandidateEvent> candidatePolicy()
{
    FlowPolicy<CandidateFlowState, CandidateEvent> policy;
    policy.domain = QStringLiteral("candidate");
    policy.idleState = CandidateFlowIdle;
    policy.succeededState = CandidateFlowSucceeded;
    policy.failedState = CandidateFlowFailed;
    policy.cancelledState = CandidateFlowCancelled;
    policy.noneEvent = CandidateEvent::None;
    policy.failedEvent = CandidateEvent::Failed;
    policy.beginEvent = CandidateEvent::Begin;
    policy.retryEvent = CandidateEvent::Retry;
    // 候补有两条入口：Begin 进校验、Resume 直接进确认。成功终态上的这两条入边
    // 都属于「开下一轮」，机器据此放行动作。
    policy.entryEvents = {CandidateEvent::Begin, CandidateEvent::Resume};
    return policy;
}

} // namespace

OrderFlow::OrderFlow()
    : FlowMachine<OrderFlowState, OrderEvent, OrderContext>(orderPolicy())
{
    const OrderFlowState states[] = {
        OrderFlowIdle, OrderFlowCheckingUser, OrderFlowSubmitting,
        OrderFlowInitializing, OrderFlowCheckingOrder, OrderFlowCheckingQueue,
        OrderFlowConfirming, OrderFlowWaitingQueue, OrderFlowCheckingResult,
        OrderFlowSucceeded, OrderFlowFailed, OrderFlowCancelled
    };
    for (OrderFlowState state : states) {
        // 每个状态都有一条 err 边（Succeeded 除外，成功不能转失败）。
        // 终态即使保留了这条边，dispatch() 也会把迟到的 Failed 直接拒掉，
        // 这样从 Failed/Cancelled 重新 Begin 时动作仍然能挂在入边上。
        if (state != OrderFlowSucceeded) {
            addTransition(state, OrderEvent::Failed, OrderFlowFailed);
        }
        if (state != OrderFlowIdle && state != OrderFlowSucceeded &&
            state != OrderFlowFailed && state != OrderFlowCancelled) {
            addTransition(state, OrderEvent::Cancelled, OrderFlowCancelled);
        }
    }

    // 瞬时失败的自环：只给"重发请求没有额外副作用"的步骤开 Retry 边。
    // Submitting/Confirming 已经把数据写到服务端，超时不能盲目重发，因此没有这条边。
    const OrderFlowState retryableStates[] = {
        OrderFlowCheckingUser, OrderFlowInitializing, OrderFlowCheckingOrder,
        OrderFlowCheckingQueue, OrderFlowWaitingQueue, OrderFlowCheckingResult
    };
    for (OrderFlowState state : retryableStates) {
        addTransition(state, OrderEvent::Retry, state);
    }

    addTransition(OrderFlowIdle, OrderEvent::Begin, OrderFlowCheckingUser);
    addTransition(OrderFlowSucceeded, OrderEvent::Begin, OrderFlowCheckingUser);
    addTransition(OrderFlowFailed, OrderEvent::Begin, OrderFlowCheckingUser);
    addTransition(OrderFlowCancelled, OrderEvent::Begin, OrderFlowCheckingUser);
    // 快速提交入口：四个入口状态都直落 Submitting，跳过 CheckingUser。
    addTransition(OrderFlowIdle, OrderEvent::FastBegin, OrderFlowSubmitting);
    addTransition(OrderFlowSucceeded, OrderEvent::FastBegin, OrderFlowSubmitting);
    addTransition(OrderFlowFailed, OrderEvent::FastBegin, OrderFlowSubmitting);
    addTransition(OrderFlowCancelled, OrderEvent::FastBegin, OrderFlowSubmitting);
    addTransition(OrderFlowCheckingUser, OrderEvent::Succeeded, OrderFlowSubmitting);
    addTransition(OrderFlowSubmitting, OrderEvent::Succeeded, OrderFlowInitializing);
    addTransition(OrderFlowInitializing, OrderEvent::Succeeded, OrderFlowCheckingOrder);
    addTransition(OrderFlowCheckingOrder, OrderEvent::Succeeded, OrderFlowCheckingQueue);
    addTransition(OrderFlowCheckingOrder, OrderEvent::ReadyToConfirm, OrderFlowConfirming);
    addTransition(OrderFlowCheckingQueue, OrderEvent::Succeeded, OrderFlowConfirming);
    addTransition(OrderFlowConfirming, OrderEvent::Succeeded, OrderFlowWaitingQueue);
    addTransition(OrderFlowConfirming, OrderEvent::Completed, OrderFlowSucceeded);
    addTransition(OrderFlowWaitingQueue, OrderEvent::Succeeded, OrderFlowCheckingResult);
    // waitTime==-1 已确认出票并拿到 orderId，直接进成功终态；
    // 不再为仅用于日志/对账的 resultOrderForDcQueue 空回执串行等一个 RTT。
    addTransition(OrderFlowWaitingQueue, OrderEvent::Completed, OrderFlowSucceeded);
    addTransition(OrderFlowCheckingResult, OrderEvent::Completed, OrderFlowSucceeded);
}

CandidateFlow::CandidateFlow()
    : FlowMachine<CandidateFlowState, CandidateEvent, CandidateContext>(candidatePolicy())
{
    const CandidateFlowState states[] = {
        CandidateFlowIdle, CandidateFlowCheckingFace, CandidateFlowSubmitting,
        CandidateFlowInitializingPassengers, CandidateFlowCheckingQueue,
        CandidateFlowWaitingDiffDate, CandidateFlowConfirming,
        CandidateFlowWaitingQueue, CandidateFlowSucceeded,
        CandidateFlowFailed, CandidateFlowCancelled
    };
    for (CandidateFlowState state : states) {
        // 与 OrderFlow 一致：边保留，终态的迟到 Failed 由 dispatch() 拒绝。
        if (state != CandidateFlowSucceeded) {
            addTransition(state, CandidateEvent::Failed, CandidateFlowFailed);
        }
        if (state != CandidateFlowIdle && state != CandidateFlowSucceeded &&
            state != CandidateFlowFailed && state != CandidateFlowCancelled) {
            addTransition(state, CandidateEvent::Cancelled, CandidateFlowCancelled);
        }
    }

    // 候补的自环：WaitingQueue 的排队轮询本来就走 Retry（见下方转移），其余只读
    // 步骤也允许瞬时错误退避重试；WaitingDiffDate 同样允许瞬时失败按 kRetryDiffDate
    // 预算重试，Submitting/Confirming 因有副作用不开这条边。
    const CandidateFlowState retryableStates[] = {
        CandidateFlowCheckingFace, CandidateFlowInitializingPassengers,
        CandidateFlowCheckingQueue, CandidateFlowWaitingDiffDate
    };
    for (CandidateFlowState state : retryableStates) {
        addTransition(state, CandidateEvent::Retry, state);
    }

    addTransition(CandidateFlowIdle, CandidateEvent::Begin, CandidateFlowCheckingFace);
    addTransition(CandidateFlowSucceeded, CandidateEvent::Begin, CandidateFlowCheckingFace);
    addTransition(CandidateFlowFailed, CandidateEvent::Begin, CandidateFlowCheckingFace);
    addTransition(CandidateFlowCancelled, CandidateEvent::Begin, CandidateFlowCheckingFace);
    addTransition(CandidateFlowWaitingDiffDate, CandidateEvent::Begin, CandidateFlowCheckingFace);
    addTransition(CandidateFlowIdle, CandidateEvent::Resume, CandidateFlowConfirming);
    addTransition(CandidateFlowSucceeded, CandidateEvent::Resume, CandidateFlowConfirming);
    addTransition(CandidateFlowFailed, CandidateEvent::Resume, CandidateFlowConfirming);
    addTransition(CandidateFlowCancelled, CandidateEvent::Resume, CandidateFlowConfirming);
    addTransition(CandidateFlowCheckingFace, CandidateEvent::Succeeded, CandidateFlowSubmitting);
    addTransition(CandidateFlowCheckingFace, CandidateEvent::ExistingOrder, CandidateFlowSucceeded);
    addTransition(CandidateFlowSubmitting, CandidateEvent::Succeeded,
                  CandidateFlowInitializingPassengers);
    addTransition(CandidateFlowInitializingPassengers, CandidateEvent::Succeeded,
                  CandidateFlowCheckingQueue);
    addTransition(CandidateFlowCheckingQueue, CandidateEvent::Succeeded, CandidateFlowConfirming);
    addTransition(CandidateFlowCheckingQueue, CandidateEvent::DiffDateRequired,
                  CandidateFlowWaitingDiffDate);
    addTransition(CandidateFlowWaitingDiffDate, CandidateEvent::Succeeded,
                  CandidateFlowConfirming);
    addTransition(CandidateFlowConfirming, CandidateEvent::Succeeded, CandidateFlowWaitingQueue);
    addTransition(CandidateFlowWaitingQueue, CandidateEvent::Retry, CandidateFlowWaitingQueue);
    addTransition(CandidateFlowWaitingQueue, CandidateEvent::Completed, CandidateFlowSucceeded);
}

bool CandidateFlow::canResume() const
{
    return hasEdge(state(), CandidateEvent::Resume);
}

CandidateEvent CandidateFlow::entryEvent(bool hasDiffDate) const
{
    // 优先选当前状态真的有边的事件：派一条不存在的边会被状态机拒掉，
    // 流程就停在原地，再也推不动。
    if (hasDiffDate && canResume()) {
        return CandidateEvent::Resume;
    }
    if (canBegin()) {
        return CandidateEvent::Begin;
    }
    if (canResume()) {
        return CandidateEvent::Resume;
    }
    return CandidateEvent::None;
}

} // namespace core::orderflow
