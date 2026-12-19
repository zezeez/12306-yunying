#include "net/transport/networkexecutor.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>

#include <mutex>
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
    if (QThread::currentThread() == thread()) {
        // 已经在网络线程：调用方就是网络侧任务，与只读快照同线程。
        // 此处仍先检查门闩——关停进行中不再执行网络侧任务。
        if (m_shutdown.load(std::memory_order_acquire)) {
            if (m_log) {
                m_log->post(_("网络已关停，本次操作被忽略"));
            }
            return;
        }
        fn();
        return;
    }

    // R2-P2-04：跨线程投递用同一把锁保护「检查门闩 + invokeMethod(this)」。
    // 与 markShutdown() 互斥：一旦 markShutdown() 拿到锁并置位，后续 post 在锁内
    // 复查必被拒绝；而在此之前进入的 post 会先完成 invokeMethod(this) 再放锁。
    // 于是 markShutdown() 返回后，绝无调用方仍停在 invokeMethod(this) 中，
    // 调用方随后 reset(executor) 销毁 this 不再有 TOCTOU 悬空。
    std::lock_guard<std::mutex> guard(m_postMutex);
    if (m_shutdown.load(std::memory_order_acquire)) {
        // 关停之后协议对象可能已经 delete：排队进来的工作单元只会踩空指针。
        if (m_log) {
            m_log->post(_("网络已关停，本次操作被忽略"));
        }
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
        // T4：非界面线程投递且无投递前钩子时，快照可能过期。显式记录到
        // LogBus，而不是静默继续——release 下用户也能在日志栏看见。
        m_log->post(_("非界面线程投递且无投递前钩子，配置快照可能过期"));
    }

    QMetaObject::invokeMethod(this, [this, task = std::move(fn)]() mutable {
        // 第二道门闩：在网络线程真正执行前复查。若排队期间已关停，直接丢弃。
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
    // 与跨线程 post 共享同一把锁：拿到锁即表示此刻没有 post 停在
    // invokeMethod(this) 中；置位后再放锁，之后的新投递都会被拒绝。
    std::lock_guard<std::mutex> guard(m_postMutex);
    m_shutdown.store(true, std::memory_order_release);
}

} // namespace net
