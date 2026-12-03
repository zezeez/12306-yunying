#include "net/transport/networkexecutor.h"

#include <QDebug>
#include <QMetaObject>
#include <QThread>

#include <utility>

namespace net {

NetworkExecutor::NetworkExecutor(QObject *parent)
    : QObject(parent)
{
}

void NetworkExecutor::setBeforePostHook(std::function<void()> hook)
{
    m_beforePostHook = std::move(hook);
}

void NetworkExecutor::post(std::function<void()> fn)
{
    if (m_shutdown.load(std::memory_order_acquire)) {
        // 关停之后协议对象已经 delete：排队进来的工作单元只会踩空指针。
        qWarning() << "post() after shutdown ignored";
        return;
    }
    if (QThread::currentThread() == thread()) {
        // 已经在网络线程：调用方就是网络侧任务，它与只读快照同线程，无需投递前准备。
        fn();
        return;
    }
    // 钩子在调用方线程执行：活配置只有界面线程可读写，界面→网络的投递正好在这里。
    if (m_beforePostHook) {
        m_beforePostHook();
    }
    // 门闩检查做两遍：第一次挡住"关停后才发起"的命令，第二次在网络线程真正执行前
    // 挡住"检查通过但排队期间才关停"的任务。atomic 消除了读写的 UB，但只靠一次
    // 检查仍会让已排队的工作单元碰上正在析构的协议对象。
    QMetaObject::invokeMethod(this, [this, task = std::move(fn)]() mutable {
        if (m_shutdown.load(std::memory_order_acquire)) {
            qWarning() << "queued work dropped after shutdown";
            return;
        }
        task();
    }, Qt::QueuedConnection);
}

void NetworkExecutor::markShutdown()
{
    m_shutdown.store(true, std::memory_order_release);
}

} // namespace net
