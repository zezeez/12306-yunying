#include "net/transport/networkexecutor.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>

#include <utility>

#include "core/domain/literals.h"
#include "core/log/log_bus.h"

namespace net {

NetworkExecutor::NetworkExecutor(std::function<bool()> beforePostHook,
                                 core::LogBus *log, QObject *parent)
    : QObject(parent)
    , m_beforePostHook(std::move(beforePostHook))
    , m_log(log)
{
}

void NetworkExecutor::post(std::function<void()> fn)
{
    if (m_shutdown.load(std::memory_order_acquire)) {
        // 关停之后协议对象已经 delete：排队进来的工作单元只会踩空指针。
        if (m_log) {
            m_log->post(_("网络已关停，本次操作被忽略"));
        }
        return;
    }
    if (QThread::currentThread() == thread()) {
        // 已经在网络线程：调用方就是网络侧任务，它与只读快照同线程，无需投递前准备。
        fn();
        return;
    }
    // 钩子在调用方线程执行：活配置只有界面线程可读写，界面→网络的投递正好在这里。
    if (m_beforePostHook) {
        // 拒绝刷新也要让调用方看得见：过去 ensureFresh() 在非 GUI 线程只往
        // stderr 打一行 warning，任务却照常执行并静默拿着旧快照，现场无从追溯。
        if (!m_beforePostHook() && m_log) {
            m_log->post(_("投递前钩子拒绝刷新配置快照，本次操作仍会执行但可能使用旧快照"));
        }
    } else if (m_log && QCoreApplication::instance() &&
               QThread::currentThread() != QCoreApplication::instance()->thread()) {
        // T4：非界面线程投递且未装配投递前钩子时，快照可能过期。显式记录到
        // LogBus，而不是静默继续——release 下用户也能在日志栏看见。
        m_log->post(_("非界面线程投递且无投递前钩子，配置快照可能过期"));
    }
    // 门闩检查做两遍：第一次挡住"关停后才发起"的命令，第二次在网络线程真正执行前
    // 挡住"检查通过但排队期间才关停"的任务。atomic 消除了读写的 UB，但只靠一次
    // 检查仍会让已排队的工作单元碰上正在析构的协议对象。
    QMetaObject::invokeMethod(this, [this, task = std::move(fn)]() mutable {
        if (m_shutdown.load(std::memory_order_acquire)) {
            if (m_log) {
                m_log->post(_("网络已关停，排队中的操作被丢弃"));
            }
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
