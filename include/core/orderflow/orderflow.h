#ifndef CORE_ORDERFLOW_ORDERFLOW_H
#define CORE_ORDERFLOW_ORDERFLOW_H

#include "core/orderflow/flow_context.h"
#include "core/orderflow/flow_machine.h"

#include <QMetaType>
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

// 哪一条流程：订单还是候补。两条流程各有一台状态机，但对外只暴露一种
// 终态事实，界面不需要为两条流程各写一套处理。
enum class FlowKind {
    Order,
    Candidate,
};

// 终态的两种结果。成功不在这条事实里：成功由 orderSucceeded 与
// candidateFinished 各自报告；出票详情由 ticketedNoticeReady 的值对象承载，
// 文案与模板归 app 层，net 不生成提示字符串。
enum class FlowOutcome {
    Failed,
    Cancelled,
};

// 一条流程走到终态时对外发出的事实。
//
// 失效场景：失败事实散落在各个回包解析函数里（emit orderFailed），有的甚至
// 发生在「决定要不要重试」之前：界面会先收到失败、流程却还在重试。
// 候补侧更是完全没有对外通知——人证核验未通过、排队超过余票、重试
// 预算耗尽都不告诉界面，界面于是继续抓票，用户看到的是「票没抢到，
// 程序还在一直刷」。
//
// 现在失败只在终态钩子里产生一次：解析函数只返回事件，失败的事实由
// 状态机的出口统一产出。
struct FlowTermination {
    FlowKind kind = FlowKind::Order;
    FlowOutcome outcome = FlowOutcome::Failed;
    // 为什么失败：会话失效 / 瞬时 / 业务拒绝 / 协议错误 / 致命。
    core::FailureCategory category = core::FailureCategory::None;
    // 给用户看的短说明：不含证件号、token 等敏感内容。
    QString detail;
    // 本轮冻结的配置快照。终态事实的消费者必须用它做本轮决策，
    // 不能读可被用户中途改写的实时配置——那样会出现「前半轮按旧配置、
    // 后半轮按新配置」的决策撕裂。
    std::shared_ptr<const ConfigData> config;
};

// 状态机只接收「这一步的结果」，不接收「下一步是哪个状态」。
// 实现函数做完一步（发请求、处理响应）后返回事件，状态机按 (当前状态, 事件) 查表：
// 成功类事件走 next 边，Failed 走 err 边，Cancelled 走取消边。目标状态只存在于表里。
enum class OrderEvent {
    None,            // 本步不推进状态（数据不全、继续等待等）
    Begin,           // 开始一轮下单
    FastBegin,       // 快速提交开新一轮：跳过 checkUser 直接提交订单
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

// 每条流程一份的重试策略。失效场景：订单与候补共用 flowretry 的全局常量，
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
    // WaitingDiffDate 只有 Begin 边。失效场景：入口按"有没有改签日期数据"选事件，
    // 在这个状态里数据必然非空，于是永远选 Resume，被状态机拒掉，
    // 流程就永久停在 WaitingDiffDate。hasDiffDate 只在两条边都可用时
    // 用来挑更合适的那条（已有改签日期就直接确认）。
    CandidateEvent entryEvent(bool hasDiffDate) const;
};

} // namespace core::orderflow

// 终态事实要跨线程从网络线程送到界面线程，需要能投递。
Q_DECLARE_METATYPE(core::orderflow::FlowTermination)

#endif // CORE_ORDERFLOW_ORDERFLOW_H
