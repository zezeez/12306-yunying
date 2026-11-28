#include "core/orderflow/orderflow.h"

#include <QDebug>

namespace app {

OrderFlow::OrderFlow()
{
    const OrderFlowState states[] = {
        OrderFlowIdle, OrderFlowCheckingUser, OrderFlowSubmitting,
        OrderFlowInitializing, OrderFlowCheckingOrder, OrderFlowCheckingQueue,
        OrderFlowConfirming, OrderFlowWaitingQueue, OrderFlowCheckingResult,
        OrderFlowSucceeded, OrderFlowFailed, OrderFlowCancelled
    };
    auto addTransition = [this](OrderFlowState from, OrderFlowState to) {
        orderMachine[from][to] = [to] { return to; };
    };
    for (OrderFlowState state : states) {
        if (state != OrderFlowSucceeded) {
            addTransition(state, OrderFlowFailed);
        }
        if (state != OrderFlowIdle && state != OrderFlowSucceeded &&
            state != OrderFlowFailed && state != OrderFlowCancelled) {
            addTransition(state, OrderFlowCancelled);
        }
    }

    addTransition(OrderFlowIdle, OrderFlowCheckingUser);
    addTransition(OrderFlowSucceeded, OrderFlowCheckingUser);
    addTransition(OrderFlowFailed, OrderFlowCheckingUser);
    addTransition(OrderFlowCancelled, OrderFlowCheckingUser);
    addTransition(OrderFlowCheckingUser, OrderFlowSubmitting);
    addTransition(OrderFlowSubmitting, OrderFlowInitializing);
    addTransition(OrderFlowInitializing, OrderFlowCheckingOrder);
    addTransition(OrderFlowCheckingOrder, OrderFlowCheckingQueue);
    addTransition(OrderFlowCheckingOrder, OrderFlowConfirming);
    addTransition(OrderFlowCheckingQueue, OrderFlowConfirming);
    addTransition(OrderFlowConfirming, OrderFlowWaitingQueue);
    addTransition(OrderFlowConfirming, OrderFlowSucceeded);
    addTransition(OrderFlowWaitingQueue, OrderFlowCheckingResult);
    addTransition(OrderFlowCheckingResult, OrderFlowSucceeded);
}

OrderFlowState OrderFlow::state() const
{
    return currentState;
}

bool OrderFlow::transition(OrderFlowState next)
{
    // 一次转移分两步：先确认 previousState -> next 这条边存在，再由这条边的 handler
    // 决定实际落点；落点必须同样是 previousState 出发的合法边，否则整次转移作废、
    // currentState 保持不变。任何情况下都不在半途改动状态，避免回滚逻辑。
    const OrderFlowState previousState = currentState;
    const auto from = orderMachine.find(previousState);
    if (from == orderMachine.end()) {
        qWarning() << "Rejected order flow transition" << static_cast<int>(previousState)
                   << "->" << static_cast<int>(next);
        return false;
    }
    const auto edge = from->second.find(next);
    if (edge == from->second.end()) {
        qWarning() << "Rejected order flow transition" << static_cast<int>(previousState)
                   << "->" << static_cast<int>(next);
        return false;
    }

    const OrderFlowState resolvedState = edge->second();
    if (from->second.find(resolvedState) == from->second.end()) {
        qWarning() << "Rejected order flow handler result" << static_cast<int>(previousState)
                   << "->" << static_cast<int>(resolvedState);
        return false;
    }

    currentState = resolvedState;
    return true;
}

bool OrderFlow::setTransitionHandler(OrderFlowState current, OrderFlowState next,
                                    const TransitionHandler &handler)
{
    std::map<OrderFlowState, std::map<OrderFlowState, TransitionHandler>>::iterator
        transition = orderMachine.find(current);
    if (!handler || transition == orderMachine.end() ||
        transition->second.find(next) == transition->second.end()) {
        qWarning() << "Rejected order flow handler registration"
                   << static_cast<int>(current) << "->" << static_cast<int>(next);
        return false;
    }
    transition->second[next] = handler;
    return true;
}

bool OrderFlow::isActive() const
{
    return currentState != OrderFlowIdle &&
           currentState != OrderFlowSucceeded &&
           currentState != OrderFlowFailed &&
           currentState != OrderFlowCancelled;
}

CandidateFlowState CandidateFlow::state() const
{
    return currentState;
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
    auto addTransition = [this](CandidateFlowState from, CandidateFlowState to) {
        candidateMachine[from][to] = [to] { return to; };
    };
    for (CandidateFlowState state : states) {
        if (state != CandidateFlowSucceeded) {
            addTransition(state, CandidateFlowFailed);
        }
        if (state != CandidateFlowIdle && state != CandidateFlowSucceeded &&
            state != CandidateFlowFailed && state != CandidateFlowCancelled) {
            addTransition(state, CandidateFlowCancelled);
        }
    }

    addTransition(CandidateFlowIdle, CandidateFlowCheckingFace);
    addTransition(CandidateFlowSucceeded, CandidateFlowCheckingFace);
    addTransition(CandidateFlowFailed, CandidateFlowCheckingFace);
    addTransition(CandidateFlowCancelled, CandidateFlowCheckingFace);
    addTransition(CandidateFlowCheckingFace, CandidateFlowSubmitting);
    addTransition(CandidateFlowCheckingFace, CandidateFlowSucceeded);
    addTransition(CandidateFlowSubmitting, CandidateFlowInitializingPassengers);
    addTransition(CandidateFlowInitializingPassengers, CandidateFlowCheckingQueue);
    addTransition(CandidateFlowCheckingQueue, CandidateFlowWaitingDiffDate);
    addTransition(CandidateFlowCheckingQueue, CandidateFlowConfirming);
    addTransition(CandidateFlowWaitingDiffDate, CandidateFlowConfirming);
    addTransition(CandidateFlowConfirming, CandidateFlowWaitingQueue);
    addTransition(CandidateFlowWaitingQueue, CandidateFlowWaitingQueue);
    addTransition(CandidateFlowWaitingQueue, CandidateFlowSucceeded);
}

bool CandidateFlow::transition(CandidateFlowState next)
{
    const CandidateFlowState previousState = currentState;
    std::map<CandidateFlowState, std::map<CandidateFlowState, TransitionHandler>>::const_iterator
        current = candidateMachine.find(previousState);
    if (current == candidateMachine.end() || current->second.find(next) == current->second.end()) {
        qWarning() << "Rejected candidate flow transition"
                   << static_cast<int>(previousState) << "->"
                   << static_cast<int>(next);
        return false;
    }

    currentState = next;
    const CandidateFlowState resolvedState = current->second.find(next)->second();
    std::map<CandidateFlowState, std::map<CandidateFlowState, TransitionHandler>>::const_iterator
        resolved = candidateMachine.find(previousState);
    if (resolved == candidateMachine.end() ||
        resolved->second.find(resolvedState) == resolved->second.end()) {
        if (currentState == next) {
            currentState = previousState;
        }
        qWarning() << "Rejected candidate flow handler result"
                   << static_cast<int>(previousState) << "->"
                   << static_cast<int>(resolvedState);
        return false;
    }
    if (currentState == next) {
        currentState = resolvedState;
    }
    return true;
}

bool CandidateFlow::setTransitionHandler(CandidateFlowState current,
                                        CandidateFlowState next,
                                        const TransitionHandler &handler)
{
    std::map<CandidateFlowState,
             std::map<CandidateFlowState, TransitionHandler>>::iterator
        transition = candidateMachine.find(current);
    if (!handler || transition == candidateMachine.end() ||
        transition->second.find(next) == transition->second.end()) {
        qWarning() << "Rejected candidate flow handler registration"
                   << static_cast<int>(current) << "->"
                   << static_cast<int>(next);
        return false;
    }
    transition->second[next] = handler;
    return true;
}

bool CandidateFlow::isActive() const
{
    return currentState != CandidateFlowIdle &&
           currentState != CandidateFlowSucceeded &&
           currentState != CandidateFlowFailed &&
           currentState != CandidateFlowCancelled;
}

}
