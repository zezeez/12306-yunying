#ifndef NET_NETWORKEXECUTOR_H
#define NET_NETWORKEXECUTOR_H

#include <QObject>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace core { class LogBus; }

namespace net {

// 跨线程存活令牌：引用计数原子安全，取代 QPointer 在界面线程与网络线程之间
// 传递（QPointer 的 guard 链表不是线程安全的，跨线程拷贝/析构会数据竞争）。
// 组合根在销毁网络栈之前置 false；网络侧任务在执行目标对象前必须判活。
using AliveToken = std::shared_ptr<std::atomic<bool>>;

// 网络线程的调度器：把一次网络域操作投递到它所在的线程。
//
// 它只做两件事：投递（含"已在网络线程就直接执行"）与关停门闩（关停后拒绝新任务）。
// 跨线程投递前调用方需要做的准备工作（例如把活配置发布成只读快照）由组合根在
// 构造期通过 beforePostHook 注入，调度器本身不认识任何配置类型——通用调度器不该
// 隐式依赖"调用方必须在界面线程"和"某个全局单例"这两件事。
// 钩子返回 false 表示准备工作被拒绝（例如调用方不在界面线程）：此时配置快照
// 可能过期，任务必须被拒绝，而不是带着陈旧快照继续执行。
// 界面只需要持有这一个对象就能发命令，不必再持有整个 NetHelper。
class NetworkExecutor : public QObject
{
    Q_OBJECT
public:
    // log 可为空：关停后丢弃任务是真实故障，注入日志总线才能被用户看见。
    // T4：beforePostHook 作为构造期常量传入，删除 setBeforePostHook + CAS。
    // 类型上表达「构造后不再修改」，post() 的读取与写入不再有时间窗口。
    // 钩子只在"跨线程投递前、调用方所在线程"执行；已经在网络线程时不会调用。
    // 返回 false = 准备工作失败（如非界面线程），调用方会看到日志诊断。
    explicit NetworkExecutor(std::function<bool()> beforePostHook = {},
                             core::LogBus *log = nullptr, QObject *parent = nullptr);

    // 当前线程已是本对象所在线程时直接执行，否则排队投递。
    // 返回 true = 任务已被接受（进入执行或入队）；返回 false = 被钩子或关停门闩拒绝。
    bool post(std::function<void()> fn);

    // 关停门闩：之后投递进来的任务全部丢弃并告警（协议对象可能已经析构）。
    // 返回时保证没有任何 post() 正停在 invokeMethod(this, ...) 的临界区里，
    // 调用方随后销毁本对象是安全的（R2-P2-04）。
    void markShutdown();

private:
    // 构造期常量：之后只读，线程安全由「构造完成即发布」保证。
    const std::function<bool()> m_beforePostHook;
    std::atomic<bool> m_shutdown{false};
    // R2-P2-04：把 post() 的「检查门闩 + invokeMethod(this)」与 markShutdown()
    // 串成同一临界区。markShutdown() 返回后不会再有对 this 的投递调用，
    // 消除 TOCTOU 悬空。
    std::mutex m_postMutex;
    core::LogBus *m_log = nullptr;
    static void runGuarded(const std::function<void()> &task, core::LogBus *log);
};

} // namespace net

#endif // NET_NETWORKEXECUTOR_H
