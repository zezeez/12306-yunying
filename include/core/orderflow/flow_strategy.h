#ifndef CORE_ORDERFLOW_FLOW_STRATEGY_H
#define CORE_ORDERFLOW_FLOW_STRATEGY_H

#include "core/orderflow/flow_context.h"
#include "core/orderflow/flow_epoch.h"
#include "core/orderflow/orderflow.h"

#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <utility>

class QTimer;

namespace core::orderflow {

// 一条流程一份的运行策略。订单与候补各持一个实例，下面这些东西不再散落在
// OrderFlowImpl 里靠 isOrderFlow(bool) 分流：
//   - 代次：只有本流程的启动命令推进，停止/换代次作废本流程在途回包；
//   - 重试：预算、退避参数与计时器都在本对象里，两条流程可以不同配置；
//   - 状态校验：实际状态由注入的状态机读取器给出，调用点不再写死期望状态比较；
//   - 回包包装：捕获发出请求时的代次，迟到回包在本对象里统一丢弃。
//
// 它不是 QObject：计时器挂给外部传入的父对象（OrderFlowImpl 自己），生命周期
// 仍由策略对象显式收口，避免「谁负责删」的隐式约定。
class FlowStrategy
{
public:
    using StateProvider = std::function<int()>;

    explicit FlowStrategy(QString domain, QObject *timerParent = nullptr);
    ~FlowStrategy();

    FlowStrategy(const FlowStrategy &) = delete;
    FlowStrategy &operator=(const FlowStrategy &) = delete;

    const QString &domain() const { return m_domain; }
    void setStateProvider(StateProvider provider) { m_stateProvider = std::move(provider); }
    RetryPolicy &retryPolicy() { return m_retryPolicy; }
    const RetryPolicy &retryPolicy() const { return m_retryPolicy; }

    // 代次：本流程独有，与另一条流程互不影响。
    std::uint64_t beginEpoch() { return m_epoch.begin(); }
    std::uint64_t epoch() const { return m_epoch.value(); }
    void invalidateEpoch() { m_epoch.invalidate(); }
    bool isCurrentEpoch(std::uint64_t epoch) const { return m_epoch.isCurrent(epoch); }

    // 回包回调的守卫：actual 由状态机读取器给出，不是调用方传进来的布尔。
    // 期望状态由各回包函数声明（它知道自己处理的是哪一步），但比较、告警与
    // 丢弃决策统一在这里，不再有 isOrderFlow/isCandidateFlow 两套实现。
    template <typename State>
    bool expect(State expected, const char *stage) const
    {
        const int actual = m_stateProvider ? m_stateProvider() : -1;
        if (actual == static_cast<int>(expected)) {
            return true;
        }
        reportUnexpectedState(actual, static_cast<int>(expected), stage);
        return false;
    }

    // 重试预算：每个阶段各自计数，预算与策略都属于本流程。
    bool consumeRetryBudget(FlowContext &context, const char *stageKey) const;
    int currentAttempt(const FlowContext &context, const char *stageKey) const;

    // 重试计时器由策略对象持有；换代次或进入终态时统一撤销。
    void scheduleRetry(int delayMs, const std::function<void()>& action);
    void stopRetry();
    bool hasPendingRetry() const { return m_retryTimer != nullptr; }

    // 轮询计时器同样按流程归属：创建、改间隔、停止都由策略对象负责，
    // 实现类不再持有成对 queryOrderTimer / queryCandidateTimer。
    // action 以最后一次调用为准：每次调用都会替换之前的轮询动作。
    void startPollTimer(int intervalMs, const std::function<void()>& action);
    void stopPollTimer();
    bool hasPollTimer() const { return m_pollTimer != nullptr; }

    // 回包包装：捕获发出请求时本流程的代次，换代次后旧回包自动丢弃。
    // 模板化是为了不在 core 里前置声明 QNetworkReply——core 不依赖 QtNetwork。
    template <typename Reply, typename Handler>
    std::function<void(Reply *)> wrapReply(Handler handler) const
    {
        const auto captured = m_epoch.value();
        return [this, captured, handler](Reply *reply) {
            if (!m_epoch.isCurrent(captured)) {
                reportStaleReply();
                return;
            }
            handler(reply);
        };
    }

private:
    void reportUnexpectedState(int actual, int expected, const char *stage) const;
    void reportStaleReply() const;

    QString m_domain;
    QObject *m_timerParent = nullptr;
    QTimer *m_retryTimer = nullptr;
    QTimer *m_pollTimer = nullptr;
    // 当前轮询动作；startPollTimer() 每次覆盖它，旧动作不会被静默保留。
    std::function<void()> m_pollAction;
    StateProvider m_stateProvider;
    RetryPolicy m_retryPolicy;
    FlowEpoch m_epoch;
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_STRATEGY_H
