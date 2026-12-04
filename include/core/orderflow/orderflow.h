#ifndef CORE_ORDERFLOW_ORDERFLOW_H
#define CORE_ORDERFLOW_ORDERFLOW_H

#include "core/orderflow/flow_context.h"
#include "core/orderflow/flow_machine.h"

#include <QString>

namespace core::orderflow {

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
    Retry,           // 瞬时失败后的有界重试：留在当前步骤，由动作重发该步请求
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

// 瞬时失败的重试参数。退避算法只有一份实现：RetryPolicy::delayMs。
// 阶段自己的计数放在各自的 FlowContext 里，
// 提交/确认这类有副作用的步骤不使用它（超时后盲目重发可能重复下单）。
namespace flowretry {

inline constexpr int kMaxAttempts = 3;
inline constexpr int kBaseDelayMs = 400;
inline constexpr int kMaxDelayMs = 4000;

} // namespace flowretry

// 每条流程一份的重试策略。以前订单与候补共用 flowretry 的全局常量，
// 「能不能重试」还靠调用点传一个 Optional<State> 来表达；现在策略随流程对象走，
// 能力由状态机的 Retry 出边决定，调用点不再传流程状态。
struct RetryPolicy {
    int maxAttempts = flowretry::kMaxAttempts;
    int baseDelayMs = flowretry::kBaseDelayMs;
    int maxDelayMs = flowretry::kMaxDelayMs;

    bool canAttempt(int attempt) const { return attempt > 0 && attempt <= maxAttempts; }
    // 第 attempt 次重试的退避间隔，用本策略自己的参数计算。
    // 这是退避算法的唯一实现（原先 flowretry::delayMs 与它重复了同一套移位逻辑）。
    int delayMs(int attempt) const;
};

// 下单状态机：转移表由构造函数固定，运行期只允许给已有边挂动作，不能再改结构。
// 机器行为（动作失败怎么走、终态钩子什么时候跑）由 FlowMachine 统一实现，
// 这里只提供订单自己的策略与转移表。
class OrderFlow : public FlowMachine<OrderFlowState, OrderEvent, OrderContext>
{
public:
    OrderFlow();
};

// 候补状态机，结构同 OrderFlow。
class CandidateFlow : public FlowMachine<CandidateFlowState, CandidateEvent, CandidateContext>
{
public:
    CandidateFlow();

    // 候补的 Begin/Resume 两条入口分别查询，避免调用方再写一份状态白名单。
    bool canResume() const;

    // 入口该派哪个事件：由状态机的可用边决定，不由数据残留反推。
    //
    // WaitingDiffDate 只有 Begin 边。以前入口按"有没有改签日期数据"选事件，
    // 在这个状态里数据必然非空，于是永远选 Resume，被状态机拒掉，
    // 流程就永久停在 WaitingDiffDate。hasDiffDate 只在两条边都可用时
    // 用来挑更合适的那条（已有改签日期就直接确认）。
    CandidateEvent entryEvent(bool hasDiffDate) const;
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_ORDERFLOW_H
