#include "core/orderflow/flow_strategy.h"

#include <QDebug>
#include <QTimer>

namespace core::orderflow {

FlowStrategy::FlowStrategy(QString domain, QObject *timerParent)
    : m_domain(std::move(domain)),
      m_timerParent(timerParent)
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

void FlowStrategy::scheduleRetry(int delayMs, const std::function<void()>& action)
{
    stopRetry();
    // 计时器挂给外部父对象：策略对象不是 QObject，但同一流程的计时器必须跟
    // OrderFlowImpl 走，析构与线程归属都由它负责。
    m_retryTimer = new QTimer(m_timerParent);
    m_retryTimer->setSingleShot(true);
    m_retryTimer->setInterval(delayMs);
    const auto captured = m_epoch.value();
    // 排期时的流程状态也记下来：换代次或本步已经被其它回包推进，旧重试都不该再发。
    // 状态来自注入的状态机读取器，策略对象不认识具体状态枚举。
    const int stateAtSchedule = m_stateProvider ? m_stateProvider() : -1;
    const auto onTimeout = [this, captured, stateAtSchedule, action]() {
        stopRetry();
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
    if (m_timerParent) {
        QObject::connect(m_retryTimer, &QTimer::timeout, m_timerParent, onTimeout);
    } else {
        QObject::connect(m_retryTimer, &QTimer::timeout, onTimeout);
    }
    m_retryTimer->start();
}

void FlowStrategy::stopRetry()
{
    if (!m_retryTimer) {
        return;
    }
    m_retryTimer->stop();
    m_retryTimer->deleteLater();
    m_retryTimer = nullptr;
}

void FlowStrategy::startPollTimer(int intervalMs, const std::function<void()>& action)
{
    // 轮询动作以最后一次调用为准。旧实现只在第一次创建计时器时连接 action，
    // 之后传入的新 lambda 被静默丢弃——调用方以为换掉了轮询逻辑，实际仍在跑
    // 第一次的动作。这里把动作存进成员，统一的槽每次转发到当前动作。
    m_pollAction = action;
    if (!m_pollTimer) {
        m_pollTimer = new QTimer(m_timerParent);
        const auto invoke = [this]() {
            if (m_pollAction) {
                m_pollAction();
            }
        };
        if (m_timerParent) {
            QObject::connect(m_pollTimer, &QTimer::timeout, m_timerParent, invoke);
        } else {
            QObject::connect(m_pollTimer, &QTimer::timeout, invoke);
        }
    }
    m_pollTimer->setInterval(intervalMs);
    m_pollTimer->start();
}

void FlowStrategy::stopPollTimer()
{
    if (!m_pollTimer) {
        return;
    }
    m_pollTimer->stop();
    m_pollTimer->deleteLater();
    m_pollTimer = nullptr;
    m_pollAction = nullptr;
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
