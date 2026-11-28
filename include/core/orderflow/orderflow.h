#ifndef CORE_ORDERFLOW_ORDERFLOW_H
#define CORE_ORDERFLOW_ORDERFLOW_H

#include "core/orderflow/flow_context.h"

#include <functional>
#include <map>
#include <utility>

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

// 状态机只接收「这一步的结果」，不接收「下一步是哪个状态」。
// 实现函数做完一步（发请求、处理响应）后返回事件，状态机按 (当前状态, 事件) 查表：
// 成功类事件走 next 边，Failed 走 err 边，Cancelled 走取消边。目标状态只存在于表里。
enum class OrderEvent {
    None,            // 本步不推进状态（数据不全、继续等待等）
    Begin,           // 开始一轮下单
    Succeeded,       // 当前状态的主流程成功
    ReadyToConfirm,  // 余票充足，跳过排队直接确认
    Completed,       // 下单已完成
    Failed,          // 失败，走 err 边
    Cancelled        // 用户取消
};

enum class CandidateEvent {
    None,              // 本步不推进状态（数据不全、继续等待等）
    Begin,             // 开始一轮候补
    Resume,            // 已有改签日期数据，直接进入确认
    Succeeded,         // 当前状态的主流程成功
    ReadyToConfirm,    // 无需改签日期，直接确认
    DiffDateRequired,  // 需要先轮询改签日期
    ExistingOrder,     // 已存在候补单，直接结束
    Retry,             // 继续排队轮询
    Completed,         // 候补提交完成
    Failed,            // 失败，走 err 边
    Cancelled          // 用户取消
};

// 下单状态机：转移表由构造函数固定，运行期只允许给已有边挂动作，不能再改结构。
class OrderFlow
{
public:
    // 边上的动作：进入目标状态前执行，通过 context 读写本次流程的数据；
    // 返回 false 表示这一步失败，状态机改走 err 边。
    using Action = std::function<bool(FlowContext &)>;

    OrderFlow();

    OrderFlowState state() const;
    bool isActive() const;

    // 把状态机拉回 Idle。这不是业务事件，是「任务已停止」后的复位，
    // 让上一轮的 Succeeded/Failed 不会影响下一轮判断。
    void reset();

    // 状态推进的唯一入口。事件决定落点，调用方不再传状态。
    bool dispatch(OrderEvent event, FlowContext &context);

    // 给转移表里已有的 (from, to) 边挂动作。
    bool setAction(OrderFlowState from, OrderFlowState to, const Action &action);

private:
    void addTransition(OrderFlowState from, OrderEvent event, OrderFlowState to);
    OrderFlowState targetOf(OrderFlowState from, OrderEvent event) const;
    bool enter(OrderFlowState from, OrderFlowState to, FlowContext &context);

    std::map<OrderFlowState, std::map<OrderEvent, OrderFlowState>> transitions;
    std::map<std::pair<OrderFlowState, OrderFlowState>, Action> actions;
    OrderFlowState currentState = OrderFlowIdle;
};

// 候补状态机，结构同 OrderFlow。
class CandidateFlow
{
public:
    using Action = std::function<bool(FlowContext &)>;

    CandidateFlow();

    CandidateFlowState state() const;
    bool isActive() const;

    // 同 OrderFlow::reset()。
    void reset();

    bool dispatch(CandidateEvent event, FlowContext &context);

    bool setAction(CandidateFlowState from, CandidateFlowState to, const Action &action);

private:
    void addTransition(CandidateFlowState from, CandidateEvent event, CandidateFlowState to);
    CandidateFlowState targetOf(CandidateFlowState from, CandidateEvent event) const;
    bool enter(CandidateFlowState from, CandidateFlowState to, FlowContext &context);

    std::map<CandidateFlowState, std::map<CandidateEvent, CandidateFlowState>> transitions;
    std::map<std::pair<CandidateFlowState, CandidateFlowState>, Action> actions;
    CandidateFlowState currentState = CandidateFlowIdle;
};

} // namespace app

#endif // CORE_ORDERFLOW_ORDERFLOW_H
