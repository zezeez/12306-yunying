#include "net/orderflow/qt_flow_timer.h"

#include <QTimer>

namespace net::orderflow {

QtFlowTimer::QtFlowTimer(QObject *parent)
    : QObject(parent)
    , m_timer(new QTimer(this))
{
    m_timer->setSingleShot(true);
    // T7：context 用本对象（QObject）而非 m_timer。QtFlowTimer 析构时 Qt 自动
    // 断开此连接，即便 m_timer 在 deleteLater 窗口期仍激活，捕获 this 的 lambda
    // 也不会在悬空对象上执行。
    QObject::connect(m_timer, &QTimer::timeout, this,
                     [this]() { onTimeout(); });
}

QtFlowTimer::~QtFlowTimer()
{
    // timeout 信号处理中 core 会重置 FlowTimer（进而析构本对象）：
    // 直接 delete QTimer 会踩在信号栈上，用 deleteLater 让事件循环安全回收。
    // context 为本对象，QObject 析构已断开 timeout→onTimeout 连接；再显式
    // stop，避免 m_timer 在回收前的窗口期内空转触发（此时已无连接，纯保险）。
    QObject::disconnect(m_timer, nullptr, this, nullptr);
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
