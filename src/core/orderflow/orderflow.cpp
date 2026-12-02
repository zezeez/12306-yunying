#include "core/orderflow/orderflow.h"

#include <QDebug>

#include <vector>

namespace core::orderflow {

namespace flowretry {

int delayMs(int attempt)
{
    if (attempt <= 1) {
        return kBaseDelayMs;
    }
    // 二分退避，避免瞬时故障下的重试风暴；上限保证用户不会无限等待。
    const int shifted = attempt - 1;
    if (shifted >= 32 / 2) {
        return kMaxDelayMs;
    }
    const long long delay = static_cast<long long>(kBaseDelayMs) << shifted;
    return delay >= kMaxDelayMs ? kMaxDelayMs : static_cast<int>(delay);
}

} // namespace flowretry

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

OrderFlow::OrderFlow()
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
    addTransition(OrderFlowCheckingUser, OrderEvent::Succeeded, OrderFlowSubmitting);
    addTransition(OrderFlowSubmitting, OrderEvent::Succeeded, OrderFlowInitializing);
    addTransition(OrderFlowInitializing, OrderEvent::Succeeded, OrderFlowCheckingOrder);
    addTransition(OrderFlowCheckingOrder, OrderEvent::Succeeded, OrderFlowCheckingQueue);
    addTransition(OrderFlowCheckingOrder, OrderEvent::ReadyToConfirm, OrderFlowConfirming);
    addTransition(OrderFlowCheckingQueue, OrderEvent::Succeeded, OrderFlowConfirming);
    addTransition(OrderFlowConfirming, OrderEvent::Succeeded, OrderFlowWaitingQueue);
    addTransition(OrderFlowConfirming, OrderEvent::Completed, OrderFlowSucceeded);
    addTransition(OrderFlowWaitingQueue, OrderEvent::Succeeded, OrderFlowCheckingResult);
    addTransition(OrderFlowCheckingResult, OrderEvent::Completed, OrderFlowSucceeded);
}

void OrderFlow::addTransition(OrderFlowState from, OrderEvent event, OrderFlowState to)
{
    transitions[from][event] = to;
}

OrderFlowState OrderFlow::targetOf(OrderFlowState from, OrderEvent event) const
{
    const auto state = transitions.find(from);
    if (state == transitions.end()) {
        return from;
    }
    const auto edge = state->second.find(event);
    if (edge == state->second.end()) {
        return from;
    }
    return edge->second;
}

OrderFlowState OrderFlow::state() const
{
    return static_cast<OrderFlowState>(currentState.load());
}

void OrderFlow::reset()
{
    currentState = OrderFlowIdle;
}

DispatchResult OrderFlow::dispatch(OrderEvent event, FlowContext &context)
{
    if (event == OrderEvent::None) {
        return DispatchResult::Rejected;
    }
    const OrderFlowState from = static_cast<OrderFlowState>(currentState.load());
    // 终态（失败/取消）已经收过尾，迟到的错误回调不再推进状态，
    // 以免同一轮清理被触发第二次。
    if (event == OrderEvent::Failed &&
        (from == OrderFlowFailed || from == OrderFlowCancelled)) {
        qWarning() << "Ignored order flow Failed event in terminal state"
                   << static_cast<int>(from);
        return DispatchResult::Rejected;
    }
    const auto state = transitions.find(from);
    if (state == transitions.end() || state->second.find(event) == state->second.end()) {
        qWarning() << "Rejected order flow event" << static_cast<int>(event)
                   << "in state" << static_cast<int>(from);
        return DispatchResult::Rejected;
    }
    return enter(from, event, state->second.at(event), context);
}

DispatchResult OrderFlow::enter(OrderFlowState from, OrderEvent event, OrderFlowState to,
                                FlowContext &context)
{
    // 终态边不带动作；其余边（含 Self 边，如候补排队重试）先执行动作，动作失败改走 err 边。
    // 动作以 (from, event) 为键：同一个目标状态可由不同事件到达，按状态对查会串用实现。
    if (to != OrderFlowFailed && to != OrderFlowCancelled) {
        const auto action = actions.find(std::make_pair(from, event));
        if (action != actions.end() && !action->second(context)) {
            qWarning() << "Order flow action failed" << static_cast<int>(from)
                       << "-" << static_cast<int>(event) << "-> " << static_cast<int>(to);
            const OrderFlowState failed = targetOf(from, OrderEvent::Failed);
            if (failed == from) {
                // Succeeded 这类状态没有 Failed 边，动作失败只能报告给调用方，状态不变。
                qWarning() << "Order flow action failed but state has no Failed edge"
                           << static_cast<int>(from);
                return DispatchResult::ActionFailedNoTerminalEdge;
            }
            currentState = failed;
            notifyTerminal(from, failed);
            return DispatchResult::ActionFailedTerminated;
        }
    }
    currentState = to;
    notifyTerminal(from, to);
    return DispatchResult::Accepted;
}

void OrderFlow::setTerminalHandler(const TerminalHandler &handler)
{
    terminalHandler = handler;
}

void OrderFlow::notifyTerminal(OrderFlowState from, OrderFlowState to)
{
    if (to != OrderFlowFailed && to != OrderFlowCancelled) {
        return;
    }
    // 只清理一次：已经在终态里（Failed 又来 Failed、取消后又补一个 Failed）
    // 说明这轮流程早就收过尾了，重复清理会让统计翻倍。
    if (from == to || from == OrderFlowFailed || from == OrderFlowCancelled) {
        return;
    }
    if (terminalHandler) {
        terminalHandler(to);
    }
}

bool OrderFlow::canAttachAction(OrderFlowState from, OrderFlowState to) const
{
    // 动作失败要能落到 Failed；Succeeded 这类没有 Failed 边的状态只允许挂不会失败的动作，
    // 否则运行期会出现「报了动作失败但状态原地不动」的假象。
    // 例外：Succeeded 的入边是“开新一轮”，动作失败时留在 Succeeded，
    // 调用方拿到 ActionFailedNoTerminalEdge 即可，不能让这条边因为护栏而丢掉动作。
    const bool isReentryFromSucceeded =
        from == OrderFlowSucceeded && to == OrderFlowCheckingUser;
    if (!isReentryFromSucceeded && from != OrderFlowFailed && from != OrderFlowCancelled &&
        targetOf(from, OrderEvent::Failed) == from) {
        qWarning() << "Rejected order flow action on a state without Failed edge"
                   << static_cast<int>(from) << "->" << static_cast<int>(to);
        return false;
    }
    return true;
}

bool OrderFlow::setAction(OrderFlowState from, OrderEvent event, OrderFlowState to,
                          const Action &action)
{
    if (!action) {
        qWarning() << "Rejected empty order flow action" << static_cast<int>(from)
                   << "-" << static_cast<int>(event) << "-> " << static_cast<int>(to);
        return false;
    }
    const auto state = transitions.find(from);
    if (state == transitions.end() || state->second.find(event) == state->second.end() ||
        state->second.at(event) != to) {
        qWarning() << "Rejected order flow action on unknown edge"
                   << static_cast<int>(from) << "-" << static_cast<int>(event)
                   << "-> " << static_cast<int>(to);
        return false;
    }
    if (!canAttachAction(from, to)) {
        return false;
    }
    actions[std::make_pair(from, event)] = action;
    return true;
}

bool OrderFlow::setAction(OrderFlowState from, OrderFlowState to, const Action &action)
{
    // 找出 from 上所有能到达 to 的事件。只有唯一一个时才能确定动作挂在哪条边上；
    // 多个事件共享同一个目标时这里拒绝，逼调用方用带事件的重载写明语义。
    std::vector<OrderEvent> events;
    const auto state = transitions.find(from);
    if (state != transitions.end()) {
        for (const auto &edge : state->second) {
            if (edge.second == to) {
                events.push_back(edge.first);
            }
        }
    }
    if (events.empty()) {
        qWarning() << "Rejected order flow action on unknown edge"
                   << static_cast<int>(from) << "->" << static_cast<int>(to);
        return false;
    }
    if (events.size() > 1) {
        qWarning() << "Rejected order flow action on ambiguous edge"
                   << static_cast<int>(from) << "->" << static_cast<int>(to)
                   << "-" << int(events.size()) << "events reach it; name the event explicitly";
        return false;
    }
    return setAction(from, events.front(), to, action);
}

bool OrderFlow::isActive() const
{
    // 只 load 一次：多次 load 之间状态可能已经迁移，会得到“既不在 A 也不在 B”的
    // 瞬时混合结论。这个函数允许从任意线程调用，它只读一个原子量。
    const int state = currentState.load(std::memory_order_acquire);
    return state != OrderFlowIdle && state != OrderFlowSucceeded &&
           state != OrderFlowFailed && state != OrderFlowCancelled;
}

namespace {

template <typename State, typename Event>
bool hasEdge(const std::map<State, std::map<Event, State>> &transitions, State state, Event event)
{
    const auto row = transitions.find(state);
    return row != transitions.end() && row->second.find(event) != row->second.end();
}

} // namespace

bool OrderFlow::canBegin() const
{
    const auto state = static_cast<OrderFlowState>(currentState.load(std::memory_order_acquire));
    return hasEdge(transitions, state, OrderEvent::Begin);
}

bool OrderFlow::canRetry() const
{
    const auto state = static_cast<OrderFlowState>(currentState.load(std::memory_order_acquire));
    return hasEdge(transitions, state, OrderEvent::Retry);
}

CandidateFlow::CandidateFlow()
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
    // 步骤也允许瞬时错误退避重试；Submitting/Confirming/WaitingDiffDate 不开这条边。
    const CandidateFlowState retryableStates[] = {
        CandidateFlowCheckingFace, CandidateFlowInitializingPassengers,
        CandidateFlowCheckingQueue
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
    addTransition(CandidateFlowConfirming, CandidateEvent::Succeeded,
                  CandidateFlowWaitingQueue);
    addTransition(CandidateFlowWaitingQueue, CandidateEvent::Retry, CandidateFlowWaitingQueue);
    addTransition(CandidateFlowWaitingQueue, CandidateEvent::Completed, CandidateFlowSucceeded);
}

void CandidateFlow::addTransition(CandidateFlowState from, CandidateEvent event,
                                 CandidateFlowState to)
{
    transitions[from][event] = to;
}

CandidateFlowState CandidateFlow::targetOf(CandidateFlowState from, CandidateEvent event) const
{
    const auto state = transitions.find(from);
    if (state == transitions.end()) {
        return from;
    }
    const auto edge = state->second.find(event);
    if (edge == state->second.end()) {
        return from;
    }
    return edge->second;
}

CandidateFlowState CandidateFlow::state() const
{
    return static_cast<CandidateFlowState>(currentState.load());
}

void CandidateFlow::reset()
{
    currentState = CandidateFlowIdle;
}

DispatchResult CandidateFlow::dispatch(CandidateEvent event, FlowContext &context)
{
    if (event == CandidateEvent::None) {
        return DispatchResult::Rejected;
    }
    const CandidateFlowState from = static_cast<CandidateFlowState>(currentState.load());
    if (event == CandidateEvent::Failed &&
        (from == CandidateFlowFailed || from == CandidateFlowCancelled)) {
        qWarning() << "Ignored candidate flow Failed event in terminal state"
                   << static_cast<int>(from);
        return DispatchResult::Rejected;
    }
    const auto state = transitions.find(from);
    if (state == transitions.end() || state->second.find(event) == state->second.end()) {
        qWarning() << "Rejected candidate flow event" << static_cast<int>(event)
                   << "in state" << static_cast<int>(from);
        return DispatchResult::Rejected;
    }
    return enter(from, event, state->second.at(event), context);
}

DispatchResult CandidateFlow::enter(CandidateFlowState from, CandidateEvent event,
                                    CandidateFlowState to, FlowContext &context)
{
    if (to != CandidateFlowFailed && to != CandidateFlowCancelled) {
        const auto action = actions.find(std::make_pair(from, event));
        if (action != actions.end() && !action->second(context)) {
            qWarning() << "Candidate flow action failed" << static_cast<int>(from)
                       << "-" << static_cast<int>(event) << "-> " << static_cast<int>(to);
            const CandidateFlowState failed = targetOf(from, CandidateEvent::Failed);
            if (failed == from) {
                qWarning() << "Candidate flow action failed but state has no Failed edge"
                           << static_cast<int>(from);
                return DispatchResult::ActionFailedNoTerminalEdge;
            }
            currentState = failed;
            notifyTerminal(from, failed);
            return DispatchResult::ActionFailedTerminated;
        }
    }
    currentState = to;
    notifyTerminal(from, to);
    return DispatchResult::Accepted;
}

void CandidateFlow::setTerminalHandler(const TerminalHandler &handler)
{
    terminalHandler = handler;
}

void CandidateFlow::notifyTerminal(CandidateFlowState from, CandidateFlowState to)
{
    if (to != CandidateFlowFailed && to != CandidateFlowCancelled) {
        return;
    }
    if (from == to || from == CandidateFlowFailed || from == CandidateFlowCancelled) {
        return;
    }
    if (terminalHandler) {
        terminalHandler(to);
    }
}

bool CandidateFlow::canAttachAction(CandidateFlowState from, CandidateFlowState to) const
{
    // Succeeded 的入边同理：开新一轮时动作失败留在 Succeeded，
    // 由调用方根据 ActionFailed 处理，不能因为“没有 Failed 出边”把动作丢掉。
    const bool isReentryFromSucceeded =
        from == CandidateFlowSucceeded &&
        (to == CandidateFlowCheckingFace || to == CandidateFlowConfirming);
    if (!isReentryFromSucceeded && from != CandidateFlowFailed &&
        from != CandidateFlowCancelled && targetOf(from, CandidateEvent::Failed) == from) {
        qWarning() << "Rejected candidate flow action on a state without Failed edge"
                   << static_cast<int>(from) << "->" << static_cast<int>(to);
        return false;
    }
    return true;
}

bool CandidateFlow::setAction(CandidateFlowState from, CandidateEvent event,
                              CandidateFlowState to, const Action &action)
{
    if (!action) {
        qWarning() << "Rejected empty candidate flow action" << static_cast<int>(from)
                   << "-" << static_cast<int>(event) << "-> " << static_cast<int>(to);
        return false;
    }
    const auto state = transitions.find(from);
    if (state == transitions.end() || state->second.find(event) == state->second.end() ||
        state->second.at(event) != to) {
        qWarning() << "Rejected candidate flow action on unknown edge"
                   << static_cast<int>(from) << "-" << static_cast<int>(event)
                   << "-> " << static_cast<int>(to);
        return false;
    }
    if (!canAttachAction(from, to)) {
        return false;
    }
    actions[std::make_pair(from, event)] = action;
    return true;
}

bool CandidateFlow::setAction(CandidateFlowState from, CandidateFlowState to,
                              const Action &action)
{
    // 同 OrderFlow::setAction：目标状态有多个入事件时拒绝，逼调用方写明事件。
    std::vector<CandidateEvent> events;
    const auto state = transitions.find(from);
    if (state != transitions.end()) {
        for (const auto &edge : state->second) {
            if (edge.second == to) {
                events.push_back(edge.first);
            }
        }
    }
    if (events.empty()) {
        qWarning() << "Rejected candidate flow action on unknown edge"
                   << static_cast<int>(from) << "->" << static_cast<int>(to);
        return false;
    }
    if (events.size() > 1) {
        qWarning() << "Rejected candidate flow action on ambiguous edge"
                   << static_cast<int>(from) << "->" << static_cast<int>(to)
                   << "-" << int(events.size()) << "events reach it; name the event explicitly";
        return false;
    }
    return setAction(from, events.front(), to, action);
}

bool CandidateFlow::isActive() const
{
    // 同 OrderFlow::isActive()：单次 load，任意线程可调。
    const int state = currentState.load(std::memory_order_acquire);
    return state != CandidateFlowIdle && state != CandidateFlowSucceeded &&
           state != CandidateFlowFailed && state != CandidateFlowCancelled;
}

bool CandidateFlow::canBegin() const
{
    const auto state = static_cast<CandidateFlowState>(currentState.load(std::memory_order_acquire));
    return hasEdge(transitions, state, CandidateEvent::Begin);
}

bool CandidateFlow::canResume() const
{
    const auto state = static_cast<CandidateFlowState>(currentState.load(std::memory_order_acquire));
    return hasEdge(transitions, state, CandidateEvent::Resume);
}

bool CandidateFlow::canRetry() const
{
    const auto state = static_cast<CandidateFlowState>(currentState.load(std::memory_order_acquire));
    return hasEdge(transitions, state, CandidateEvent::Retry);
}

} // namespace core::orderflow
