#ifndef APP_ORDERFLOW_H
#define APP_ORDERFLOW_H

#include <functional>
#include <map>

namespace app {

enum OrderFlowState {
    OrderFlowIdle,
    OrderFlowCheckingUser,
    OrderFlowSubmitting,
    OrderFlowInitializing,
    OrderFlowCheckingOrder,
    OrderFlowCheckingQueue,
    OrderFlowConfirming,
    OrderFlowWaitingQueue,
    OrderFlowCheckingResult,
    OrderFlowSucceeded,
    OrderFlowFailed,
    OrderFlowCancelled
};

enum CandidateFlowState {
    CandidateFlowIdle,
    CandidateFlowCheckingFace,
    CandidateFlowSubmitting,
    CandidateFlowInitializingPassengers,
    CandidateFlowCheckingQueue,
    CandidateFlowWaitingDiffDate,
    CandidateFlowConfirming,
    CandidateFlowWaitingQueue,
    CandidateFlowSucceeded,
    CandidateFlowFailed,
    CandidateFlowCancelled
};

class OrderFlow
{
public:
    typedef std::function<OrderFlowState()> TransitionHandler;

    OrderFlow();
    OrderFlowState state() const;
    bool transition(OrderFlowState next);
    bool setTransitionHandler(OrderFlowState current, OrderFlowState next,
                              const TransitionHandler &handler);
    bool isActive() const;

private:
    std::map<OrderFlowState, std::map<OrderFlowState, TransitionHandler>> orderMachine;
    OrderFlowState currentState = OrderFlowIdle;
};

class CandidateFlow
{
public:
    typedef std::function<CandidateFlowState()> TransitionHandler;

    CandidateFlow();
    CandidateFlowState state() const;
    bool transition(CandidateFlowState next);
    bool setTransitionHandler(CandidateFlowState current, CandidateFlowState next,
                              const TransitionHandler &handler);
    bool isActive() const;

private:
    std::map<CandidateFlowState, std::map<CandidateFlowState, TransitionHandler>> candidateMachine;
    CandidateFlowState currentState = CandidateFlowIdle;
};

}

#endif // APP_ORDERFLOW_H
