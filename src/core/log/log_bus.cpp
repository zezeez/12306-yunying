#include "core/log/log_bus.h"

#include <QMetaObject>
#include <QThread>

namespace core {

namespace {
// R2-P1-14：启动早期（LogDock 尚未订阅）日志缓冲上限，只留最近若干条，
// 避免长时间无界面（后台/测试）时无界增长。
constexpr int kMaxBufferedLogs = 500;
} // namespace

LogBus::LogBus(QObject *parent) : QObject(parent)
{
}

void LogBus::post(const QString &message, int level)
{
    // 时间戳必须在生产端（post 调用线程）取：跨线程排队后 UI 忙时多条日志
    // 会挤在同一处理时刻，用接收时刻会丢失真实顺序。
    const QDateTime timestamp = QDateTime::currentDateTime();
    // T6：把 emit 收口到 LogBus 自己的线程。信号发射本身线程安全，但依赖
    // 所有接收端显式 QueuedConnection 是调用方纪律；内部排队后，线程安全
    // 成为实现属性——任何消费者即使用 DirectConnection 也落在 LogBus 线程。
    if (QThread::currentThread() == thread()) {
        // R2-P1-14：只有"当前没有任何接收者"（启动早期、LogDock 尚未订阅）
        // 才暂存——此时 emit 等于永久丢弃。一旦有人订阅（含测试直接 connect），
        // 立即 emit，保持 LogBus 一贯的"订阅即得"语义。
        QMutexLocker locker(&m_bufferMutex);
        if (!m_flushed && receivers(SIGNAL(messageLogged(QDateTime,QString,int))) == 0) {
            if (m_buffer.size() >= kMaxBufferedLogs) {
                m_buffer.removeFirst();
            }
            m_buffer.append(Entry{timestamp, message, level});
            return;
        }
        locker.unlock();
        emit messageLogged(timestamp, message, level);
        return;
    }
    QMetaObject::invokeMethod(this, [this, timestamp, message, level]() {
        // 跨线程排队的日志落到 LogBus 线程后，按同一规则判订阅者。
        QMutexLocker locker(&m_bufferMutex);
        if (!m_flushed && receivers(SIGNAL(messageLogged(QDateTime,QString,int))) == 0) {
            if (m_buffer.size() >= kMaxBufferedLogs) {
                m_buffer.removeFirst();
            }
            m_buffer.append(Entry{timestamp, message, level});
            return;
        }
        locker.unlock();
        emit messageLogged(timestamp, message, level);
    }, Qt::QueuedConnection);
}

void LogBus::flushBuffered()
{
    // 必须在本对象线程执行：emit 收口到 LogBus 线程（T6）。
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, &LogBus::flushBuffered, Qt::QueuedConnection);
        return;
    }
    QVector<Entry> pending;
    {
        QMutexLocker locker(&m_bufferMutex);
        m_flushed = true;
        pending.swap(m_buffer);
    }
    // 按生产顺序回放，保留生产端时间戳与结构化级别。
    for (const Entry &entry : pending) {
        emit messageLogged(entry.timestamp, entry.message, entry.level);
    }
}

} // namespace core
