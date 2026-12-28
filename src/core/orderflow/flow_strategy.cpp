#include "core/orderflow/flow_strategy.h"

#include <QDebug>

namespace core::orderflow {

FlowStrategy::FlowStrategy(QString domain, TimerFactory timerFactory)
    : m_domain(std::move(domain)),
      m_timerFactory(std::move(timerFactory))
{
}

FlowStrategy::~FlowStrategy()
{
    stopRetry();
    stopPollTimer();
}

bool FlowStrategy::consumeRetryBudget(FlowContext &context, const char *stageKey) const
{
    const int attempt = currentAttempt(context, stageKey) + 1;
    if (!m_retryPolicy.canAttempt(attempt)) {
        return false;
    }
    context.setValue(QString::fromLatin1(stageKey), attempt);
    return true;
}

int FlowStrategy::currentAttempt(const FlowContext &context, const char *stageKey) const
{
    return context.value<int>(QString::fromLatin1(stageKey), 0);
}

// 取一个计时器：组合根注入工厂时用它；未注入（纯逻辑测试）时返回空，
// 对应的 schedule/start 变成 no-op，策略本身仍可测（预算、代次、状态校验）。
static std::unique_ptr<FlowTimer> makeTimer(
    const FlowStrategy::TimerFactory &factory)
{
    return factory ? factory() : std::unique_ptr<FlowTimer>();
}

void FlowStrategy::scheduleRetry(int delayMs, const std::function<void()>& action)
{
    stopRetry();
    // 计时器由注入的工厂创建（net 层实现，持 QTimer）；core 只负责"排期时要
    // 记住代次与状态"，超时回调里据此丢弃迟到/过期动作。
    m_retryTimer = makeTimer(m_timerFactory);
    if (!m_retryTimer) {
        return;
    }
    const auto captured = m_epoch.value();
    // 排期时的流程状态也记下来：换代次或本步已经被其它回包推进，旧重试都不该再发。
    // 状态来自注入的状态机读取器，策略对象不认识具体状态枚举。
    const int stateAtSchedule = m_stateProvider ? m_stateProvider() : -1;
    const auto onTimeout = [this, captured, stateAtSchedule, action]() {
        // M4：绝不在自己的超时回调里 delete 计时器。先从活动槽移出并延后
        // 析构；action() 里即使重置 FlowTimer，也不会在回调栈上销毁当前对象。
        if (m_retryTimer) {
            m_retryTimer->stop();
            m_retiredTimers.push_back(std::move(m_retryTimer));
        }
        if (!m_epoch.isCurrent(captured)) {
            reportStaleReply();
            return;
        }
        const int now = m_stateProvider ? m_stateProvider() : -1;
        if (now != stateAtSchedule) {
            reportUnexpectedState(now, stateAtSchedule, "retry");
            return;
        }
        action();
    };
    m_retryTimer->scheduleOneShot(delayMs, onTimeout);
}

void FlowStrategy::stopRetry()
{
    // 上一次回调移出的计时器此时已不在自己的回调栈上，可以安全析构。
    m_retiredTimers.clear();
    if (!m_retryTimer) {
        return;
    }
    m_retryTimer->stop();
    m_retryTimer.reset();
}

void FlowStrategy::startPollTimer(int intervalMs, const std::function<void()>& action)
{
    // 轮询动作以最后一次调用为准。旧实现只在第一次创建计时器时连接 action，
    // 之后传入的新 lambda 被静默丢弃——调用方以为换掉了轮询逻辑，实际仍在跑
    // 第一次的动作。这里每次都把最新的动作交给计时器实现。
    if (!m_pollTimer) {
        m_pollTimer = makeTimer(m_timerFactory);
    }
    if (!m_pollTimer) {
        return;
    }
    // T8：回包驱动单飞——每拍触发后立即停表，等该拍回包再重排。
    // 周期定时器若不停表，在 RTT > 轮询间隔时会叠出多个在途只读查询，
    // 每个超时回包各自扣一次重试预算，把约 41s 的容忍压到约 13s。
    const auto invoke = [this]() {
        if (m_pollTimer) {
            m_pollTimer->stop();
        }
        if (m_pollAction) {
            m_pollAction();
        }
    };
    m_pollAction = action;
    m_pollTimer->startRepeating(intervalMs, invoke);
}

void FlowStrategy::stopPollTimer()
{
    m_pollAction = nullptr;
    if (!m_pollTimer) {
        return;
    }
    m_pollTimer->stop();
    m_pollTimer.reset();
}

void FlowStrategy::reportUnexpectedState(int actual, int expected, const char *stage) const
{
    qWarning() << m_domain << "忽略回调" << QString::fromLatin1(stage)
               << "当前状态" << actual << "期望" << expected;
}

void FlowStrategy::reportStaleReply() const
{
    qInfo() << "drop stale reply from" << m_domain;
}

} // namespace core::orderflow
