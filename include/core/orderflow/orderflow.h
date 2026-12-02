#ifndef CORE_ORDERFLOW_ORDERFLOW_H
#define CORE_ORDERFLOW_ORDERFLOW_H

#include "core/orderflow/flow_context.h"

#include <functional>
#include <atomic>
#include <map>
#include <utility>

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

// dispatch() 的结果。调用方靠它区分三种情况：没有这条边、正常推进、动作失败。
// 动作失败还要再分两种，因为「是否已经收尾」决定了调用方能不能重复清理：
//   ActionFailedTerminated     动作失败，状态已落到 Failed/Cancelled，终态钩子跑过了；
//   ActionFailedNoTerminalEdge 动作失败，但该状态没有 Failed 边（如从 Succeeded 开新一轮），
//                              状态原地不动、钩子没跑，调用方不能当成已收尾。
// 返回值带 [[nodiscard]]：丢弃它等于把「事件被忽略」和「动作失败」一起吞掉，
// 生产代码统一经 OrderFlowImpl::applyOrderEvent/applyCandidateEvent 收口并记录。
enum class DispatchResult {
    Rejected,                  // 没有这条边（或事件是 None），状态未变
    Accepted,                  // 状态已推进到目标
    ActionFailedTerminated,    // 动作返回 false，状态已落到 Failed，终态钩子已跑
    ActionFailedNoTerminalEdge // 动作返回 false，但该状态没有 Failed 边，状态未变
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

// 瞬时失败的重试策略。纯函数，便于单测；阶段自己的计数放在 FlowContext 里，
// 提交/确认这类有副作用的步骤不使用它（超时后盲目重发可能重复下单）。
namespace flowretry {

inline constexpr int kMaxAttempts = 3;
inline constexpr int kBaseDelayMs = 400;
inline constexpr int kMaxDelayMs = 4000;

// 第 attempt 次重试（从 1 开始）的退避间隔：400/800/1600…封顶 4000ms。
int delayMs(int attempt);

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
    int delayMs(int attempt) const;
};

// 下单状态机：转移表由构造函数固定，运行期只允许给已有边挂动作，不能再改结构。
class OrderFlow
{
public:
    // 边上的动作：进入目标状态前执行，通过 context 读写本次流程的数据；
    // 返回 false 表示这一步失败，状态机改走 err 边。
    using Action = std::function<bool(FlowContext &)>;
    // 进入终态（Failed/Cancelled）时调用一次，用来统一清理计时器、上下文与统计。
    // 已经处在终态时再来的 Failed 事件不会重复触发。
    using TerminalHandler = std::function<void(OrderFlowState)>;

    OrderFlow();

    OrderFlowState state() const;
    // 可任意线程调用：只对 std::atomic 状态做一次 load 后比较。
    bool isActive() const;

    // 把状态机拉回 Idle。这不是业务事件，是「任务已停止」后的复位，
    // 让上一轮的 Succeeded/Failed 不会影响下一轮判断。
    void reset();

    // 当前状态能否接受 Begin/Retry。由转移表推导，调用方不再维护一份
    // 「哪些状态是入口」「哪些步骤可重试」的硬编码白名单。
    bool canBegin() const;
    bool canRetry() const;

    // 状态推进的唯一入口。事件决定落点，调用方不再传状态。
    [[nodiscard]] DispatchResult dispatch(OrderEvent event, FlowContext &context);

    // 给转移表里已有的 (from, event) 边挂动作。
    // 动作以「触发事件」为键，而不是只用 (from, to)：同一个目标状态可能由不同事件到达
    // （例如 Idle 的 Begin 与 Succeeded 的重入 Begin 都落到 CheckingUser），
    // 只按状态对挂动作会把两种语义混成一份实现。
    bool setAction(OrderFlowState from, OrderEvent event, OrderFlowState to, const Action &action);

    // 便捷重载：from 到 to 在转移表里只由唯一一个事件触发时，等价于显式传入该事件；
    // 有多个事件都能到达同一个 to 时拒绝注册（有歧义就不能替调用方猜），
    // 这样漏写事件的注册会在启动期而不是运行期暴露。
    bool setAction(OrderFlowState from, OrderFlowState to, const Action &action);

    // 终态清理钩子：失败与取消都从这里出去，各处理函数不再自己做清理。
    void setTerminalHandler(const TerminalHandler &handler);

private:
    void addTransition(OrderFlowState from, OrderEvent event, OrderFlowState to);
    OrderFlowState targetOf(OrderFlowState from, OrderEvent event) const;
    DispatchResult enter(OrderFlowState from, OrderEvent event, OrderFlowState to,
                         FlowContext &context);
    void notifyTerminal(OrderFlowState from, OrderFlowState to);
    // 把 from 经 event 到 to 的边挂上动作前的全部校验，返回是否允许注册。
    bool canAttachAction(OrderFlowState from, OrderFlowState to) const;

    std::map<OrderFlowState, std::map<OrderEvent, OrderFlowState>> transitions;
    std::map<std::pair<OrderFlowState, OrderEvent>, Action> actions;
    TerminalHandler terminalHandler;
    std::atomic<int> currentState {OrderFlowIdle};
};

// 候补状态机，结构同 OrderFlow。
class CandidateFlow
{
public:
    using Action = std::function<bool(FlowContext &)>;
    using TerminalHandler = std::function<void(CandidateFlowState)>;

    CandidateFlow();

    CandidateFlowState state() const;
    // 可任意线程调用：只对 std::atomic 状态做一次 load 后比较。
    bool isActive() const;

    // 同 OrderFlow::reset()。
    void reset();

    // 同 OrderFlow::canBegin()/canRetry()：入口与重试能力都由转移表推导。
    // 候补的 Begin/Resume 两条入口分别查询，避免调用方再写一份状态白名单。
    bool canBegin() const;
    bool canResume() const;
    bool canRetry() const;

    [[nodiscard]] DispatchResult dispatch(CandidateEvent event, FlowContext &context);

    // 同 OrderFlow::setAction：动作以触发事件为键。
    bool setAction(CandidateFlowState from, CandidateEvent event, CandidateFlowState to,
                   const Action &action);
    // 便捷重载：from 到 to 只有唯一事件可达时等价于显式版本，否则拒绝注册。
    bool setAction(CandidateFlowState from, CandidateFlowState to, const Action &action);

    // 同 OrderFlow::setTerminalHandler()。
    void setTerminalHandler(const TerminalHandler &handler);

private:
    void addTransition(CandidateFlowState from, CandidateEvent event, CandidateFlowState to);
    CandidateFlowState targetOf(CandidateFlowState from, CandidateEvent event) const;
    DispatchResult enter(CandidateFlowState from, CandidateEvent event, CandidateFlowState to,
                         FlowContext &context);
    void notifyTerminal(CandidateFlowState from, CandidateFlowState to);
    bool canAttachAction(CandidateFlowState from, CandidateFlowState to) const;

    std::map<CandidateFlowState, std::map<CandidateEvent, CandidateFlowState>> transitions;
    std::map<std::pair<CandidateFlowState, CandidateEvent>, Action> actions;
    TerminalHandler terminalHandler;
    std::atomic<int> currentState {CandidateFlowIdle};
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_ORDERFLOW_H
