#ifndef CORE_ORDERFLOW_FLOW_TIMER_H
#define CORE_ORDERFLOW_FLOW_TIMER_H

#include <functional>

namespace core::orderflow {

// 计时器的纯抽象（评审 M4：core 层不再 include QTimer、不再持有 QObject*）。
//
// 它只表达「过 N 毫秒调用这个动作」这一个能力，不关心事件循环与线程归属。
// 真正的 QTimer 由 net 层的控制器实现并持有；core 的策略对象拿到的是
// 一个注入的 FlowTimer，因此不需要"必须在有事件循环的线程里构造"这个隐含契约。
class FlowTimer
{
public:
    FlowTimer() = default;
    virtual ~FlowTimer() = default;

    FlowTimer(const FlowTimer &) = delete;
    FlowTimer &operator=(const FlowTimer &) = delete;

    // M4 契约：回调期间允许销毁本对象（action 里会 stop/重置计时器）。
    // 实现者必须在调用 action 之前把回调副本移出成员；action 返回后不得再
    // 触碰任何成员（包括日志、状态重置）。新的实现若做不到，须自行把回调
    // 投递到当前对象销毁之后执行，而不是依赖"恰好没碰成员"的巧合。
    //
    // 单次定时：重新调用会取消上一次的排期（与 QTimer::setSingleShot + start 一致）。
    virtual void scheduleOneShot(int delayMs, std::function<void()> action) = 0;
    // 周期定时：intervalMs <= 0 表示停止；每次调用以最新动作为准。
    virtual void startRepeating(int intervalMs, std::function<void()> action) = 0;
    virtual void stop() = 0;
    virtual bool active() const = 0;
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_TIMER_H
