#include "core/log/log_bus.h"

namespace core {

LogBus::LogBus(QObject *parent) : QObject(parent)
{
}

void LogBus::post(const QString &message)
{
    emit messageLogged(QDateTime::currentDateTime(), message);
}

}
