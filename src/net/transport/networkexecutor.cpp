#include "net/transport/networkexecutor.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>

#include <exception>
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

void NetworkExecutor::runGuarded(const std::function<void()> &task, core::LogBus *log)
{
    // 任务异常不得穿过 Qt 事件循环（直接导致进程中止）；至少记一条诊断日志，
    // 然后终止这一个任务，其余网络任务照常调度。
    try {
        task();
    } catch (const std::exception &e) {
        if (log) {
            log->post(QStringLiteral("网络任务异常：%1").arg(QString::fromUtf8(e.what())));
        }
    } catch (...) {
        if (log) {
            log->post(_("网络任务发生未知异常，已终止本次任务"));
        }
    }
}

bool NetworkExecutor::post(std::function<void()> fn)
{
    const bool sameThread = QThread::currentThread() == thread();

    // 钩子在调用方线程执行，且必须在 m_postMutex 之外：
    // 该钩子会做配置深拷贝与发布，与外部操作无关；若放在锁内，网络线程的
    // markShutdown() 会被一次外部配置操作拖住，钩子将来回调 executor 还会自锁死锁。
    if (!sameThread) {
        if (m_beforePostHook) {
            if (!m_beforePostHook()) {
                // 无法刷新配置快照时拒绝任务：旧快照可能带着过期的乘车日期、
                // 提交策略或通知开关去执行下单，不能"照常执行"。
                if (m_log) {
                    m_log->post(_("投递前钩子拒绝刷新配置快照，本次操作已拒绝"));
                }
                return false;
            }
        } else if (m_log && QCoreApplication::instance() &&
                   QThread::currentThread() != QCoreApplication::instance()->thread()) {
            // 非界面线程投递且无投递前钩子时，快照可能过期。显式记录到
            // LogBus，而不是静默继续——release 下用户也能在日志栏看见。
            m_log->post(_("非界面线程投递且无投递前钩子，配置快照可能过期"));
        }
    }

    // 跨线程投递用同一把锁保护「检查门闩 + invokeMethod(this)」。
    // 与 markShutdown() 互斥：一旦 markShutdown() 拿到锁并置位，后续 post 在锁内
    // 复查必被拒绝；而在此之前进入的 post 会先完成 invokeMethod(this) 再放锁。
    // 于是 markShutdown() 返回后，绝无调用方仍停在 invokeMethod(this) 中，
    // 调用方随后 reset(executor) 销毁 this 不再有 TOCTOU 悬空。
    //
    // 锁只覆盖门闩检查与投递动作，绝不覆盖任务执行：
    //   * 同线程任务在锁外执行，任务内重入 post() 或 markShutdown() 不会自锁死；
    //   * 跨线程任务只把 invokeMethod 放进锁内，排队任务本身同样在锁外运行。
    {
        std::lock_guard<std::mutex> guard(m_postMutex);
        if (m_shutdown.load(std::memory_order_acquire)) {
            // 关停之后协议对象可能已经 delete：排队进来的工作单元只会踩空指针。
            if (m_log) {
                m_log->post(_("网络已关停，本次操作被忽略"));
            }
            return false;
        }
        if (!sameThread) {
            QMetaObject::invokeMethod(this, [this, task = std::move(fn)]() mutable {
                // 第二道门闩：在网络线程真正执行前复查。若排队期间已关停，直接丢弃。
                if (m_shutdown.load(std::memory_order_acquire)) {
                    if (m_log) {
                        m_log->post(_("网络已关停，排队中的操作被丢弃"));
                    }
                    return;
                }
                runGuarded(task, m_log);
            }, Qt::QueuedConnection);
            return true;
        }
    }

    // 已经在网络线程：调用方就是网络侧任务，与只读快照同线程，锁外直接执行。
    runGuarded(fn, m_log);
    return true;
}

void NetworkExecutor::markShutdown()
{
    // 与跨线程 post 共享同一把锁：拿到锁即表示此刻没有 post 停在
    // invokeMethod(this) 中；置位后再放锁，之后的新投递都会被拒绝。
    std::lock_guard<std::mutex> guard(m_postMutex);
    m_shutdown.store(true, std::memory_order_release);
}

} // namespace net
