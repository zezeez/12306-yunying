#include "core/domain/train_description.h"

namespace core {

QString trainLabel(const QString &trainCode, const QString &fromStation, const QString &toStation)
{
    return trainCode + QStringLiteral(" (") + fromStation + QLatin1Char(' ') + toStation
           + QLatin1Char(')');
}

QString trainLabelWithTime(const QString &trainCode, const QString &fromStation, const QString &toStation,
                           const QString &startTime, const QString &arriveTime, const QString &spendTime)
{
    return trainCode + QStringLiteral(" (") + fromStation + QLatin1Char(' ') + toStation
           + QLatin1Char(' ') + startTime + QLatin1Char('-') + arriveTime
           + QLatin1Char(' ') + spendTime + QLatin1Char(')');
}

} // namespace core
