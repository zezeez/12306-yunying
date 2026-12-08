#include "net/orderflow/qt_flow_timer.h"

#include <QTimer>

namespace net::orderflow {

QtFlowTimer::QtFlowTimer(QObject *parent)
    : m_timer(new QTimer(parent))
{
    m_timer->setSingleShot(true);
    // context 用 m_timer 自身：QTimer 析构时捕获 this 的 lambda 自动断开。
    QObject::connect(m_timer, &QTimer::timeout, m_timer,
                     [this]() { onTimeout(); });
}

QtFlowTimer::~QtFlowTimer()
{
    // timeout 信号处理中 core 会重置 FlowTimer（进而析构本对象）：
    // 直接 delete QTimer 会踩在信号栈上，用 deleteLater 让事件循环安全回收。
    m_timer->stop();
    m_timer->deleteLater();
    m_timer = nullptr;
}

void QtFlowTimer::scheduleOneShot(int delayMs, std::function<void()> action)
{
    m_action = std::move(action);
    m_timer->setSingleShot(true);
    m_timer->setInterval(delayMs);
    m_timer->start();
}

void QtFlowTimer::startRepeating(int intervalMs, std::function<void()> action)
{
    if (intervalMs <= 0) {
        stop();
        return;
    }
    m_action = std::move(action);
    m_timer->setSingleShot(false);
    m_timer->setInterval(intervalMs);
    m_timer->start();
}

void QtFlowTimer::stop()
{
    m_timer->stop();
    m_action = nullptr;
}

bool QtFlowTimer::active() const
{
    return m_timer->isActive();
}

void QtFlowTimer::onTimeout()
{
    // 先把动作移出来：core 的回调可能重置 FlowTimer 并析构本对象，
    // 之后再碰成员就是 UAF。
    std::function<void()> action = std::move(m_action);
    m_action = nullptr;
    if (action) {
        action();
    }
}

} // namespace net::orderflow
