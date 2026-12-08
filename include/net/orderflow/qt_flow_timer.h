#ifndef NET_ORDERFLOW_QT_FLOW_TIMER_H
#define NET_ORDERFLOW_QT_FLOW_TIMER_H

#include "core/orderflow/flow_timer.h"

#include <QObject>
#include <functional>

class QTimer;

namespace net::orderflow {

// FlowTimer 的 Qt 实现（评审 M4）：QTimer 只出现在 net 层，
// 并挂给传入的父对象（所属网络线程），生命周期与线程归属由控制器负责。
class QtFlowTimer final : public core::orderflow::FlowTimer
{
public:
    explicit QtFlowTimer(QObject *parent);
    ~QtFlowTimer() override;

    void scheduleOneShot(int delayMs, std::function<void()> action) override;
    void startRepeating(int intervalMs, std::function<void()> action) override;
    void stop() override;
    bool active() const override;

private:
    void onTimeout();

    QTimer *m_timer = nullptr;
    std::function<void()> m_action;
};

} // namespace net::orderflow

#endif // NET_ORDERFLOW_QT_FLOW_TIMER_H
