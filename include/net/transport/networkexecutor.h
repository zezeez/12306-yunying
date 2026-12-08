#ifndef NET_NETWORKEXECUTOR_H
#define NET_NETWORKEXECUTOR_H

#include <QObject>

#include <atomic>
#include <functional>

namespace core { class LogBus; }

namespace net {

// 网络线程的调度器：把一次网络域操作投递到它所在的线程。
//
// 它只做两件事：投递（含"已在网络线程就直接执行"）与关停门闩（关停后拒绝新任务）。
// 跨线程投递前调用方需要做的准备工作（例如把活配置发布成只读快照）由组合根通过
// setBeforePostHook() 注入，调度器本身不认识任何配置类型——通用调度器不该隐式
// 依赖"调用方必须在界面线程"和"某个全局单例"这两件事。
// 界面只需要持有这一个对象就能发命令，不必再持有整个 NetHelper。
class NetworkExecutor : public QObject
{
    Q_OBJECT
public:
    // log 可为空：关停后丢弃任务是真实故障，注入日志总线才能被用户看见。
    explicit NetworkExecutor(core::LogBus *log = nullptr, QObject *parent = nullptr);

    // 组合根在网络栈构造期装配，之后不再修改（构造通过 BlockingQueuedConnection
    // 完成后才交给界面线程，因此这里没有并发读写）。
    // 钩子只在"跨线程投递前、调用方所在线程"执行；已经在网络线程时不会调用。
    // 只允许设置一次：重复设置会被拒绝，避免构造完成后有人从界面线程
    // 改写 std::function，与 post() 的读取构成数据竞争。
    void setBeforePostHook(std::function<void()> hook);

    // 当前线程已是本对象所在线程时直接执行，否则排队投递。
    void post(std::function<void()> fn);

    // 关停门闩：之后投递进来的任务全部丢弃并告警（协议对象可能已经析构）。
    void markShutdown();

private:
    std::function<void()> m_beforePostHook;
    // 钩子只允许在构造期配置一次；之后任何写入都拒绝。
    std::atomic<bool> m_hookConfigured{false};
    std::atomic<bool> m_shutdown{false};
    core::LogBus *m_log = nullptr;
};

} // namespace net

#endif // NET_NETWORKEXECUTOR_H
