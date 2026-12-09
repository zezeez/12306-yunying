#include "core/log/log_bus.h"

#include <QMetaObject>
#include <QThread>

namespace core {

LogBus::LogBus(QObject *parent) : QObject(parent)
{
}

void LogBus::post(const QString &message)
{
    // 时间戳必须在生产端（post 调用线程）取：跨线程排队后 UI 忙时多条日志
    // 会挤在同一处理时刻，用接收时刻会丢失真实顺序。
    const QDateTime timestamp = QDateTime::currentDateTime();
    // T6：把 emit 收口到 LogBus 自己的线程。信号发射本身线程安全，但依赖
    // 所有接收端显式 QueuedConnection 是调用方纪律；内部排队后，线程安全
    // 成为实现属性——任何消费者即使用 DirectConnection 也落在 LogBus 线程。
    if (QThread::currentThread() == thread()) {
        emit messageLogged(timestamp, message);
        return;
    }
    QMetaObject::invokeMethod(this, [this, timestamp, message]() {
        emit messageLogged(timestamp, message);
    }, Qt::QueuedConnection);
}

}
