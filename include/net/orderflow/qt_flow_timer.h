#ifndef NET_ORDERFLOW_QT_FLOW_TIMER_H
#define NET_ORDERFLOW_QT_FLOW_TIMER_H

#include "core/orderflow/flow_timer.h"

#include <QObject>
#include <functional>

class QTimer;

namespace net::orderflow {

// FlowTimer 的 Qt 实现（评审 M4）：QTimer 只出现在 net 层，
// 并挂给传入的父对象（所属网络线程），生命周期与线程归属由控制器负责。
// T7：本类自身也是 QObject，timeout 连接以 this 为 context——QObject 析构时
// Qt 自动断开连接，避免 deleteLater 窗口期内 QTimer 仍激活而回调悬空 this。
class QtFlowTimer final : public QObject, public core::orderflow::FlowTimer
{
    // 无需 Q_OBJECT：本类没有信号/槽/属性，继承 QObject 只为拿 connect 的
    // context 与析构自动断连能力（T7）。避免为纯实现细节引入 moc 依赖。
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
