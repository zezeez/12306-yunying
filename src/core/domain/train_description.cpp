#include "core/domain/train_description.h"

namespace core {

QString trainLabelBody(const QString &trainCode, const QString &fromStation, const QString &toStation)
{
    // 站点信息缺失时只保留车次号，避免拼出 "G1 ( 上海虹桥)" 这种半截描述。
    if (fromStation.isEmpty() || toStation.isEmpty())
    {
        return trainCode;
    }
    return trainCode + QStringLiteral(" (") + fromStation + QLatin1Char(' ') + toStation;
}

QString trainLabelWithTime(const QString &trainCode, const QString &fromStation, const QString &toStation,
                           const QString &startTime, const QString &arriveTime, const QString &spendTime)
{
    return trainCode + QStringLiteral(" (") + fromStation + QLatin1Char(' ') + toStation
           + QLatin1Char(' ') + startTime + QLatin1Char('-') + arriveTime
           + QLatin1Char(' ') + spendTime + QLatin1Char(')');
}

QString trainKeyText(const TrainIdentifyKey &key)
{
    QString body = trainLabelBody(key.trainCode(), key.fromStationName(), key.toStationName());
    if (key.fromStationName().isEmpty() || key.toStationName().isEmpty())
    {
        return body;
    }
    return body + QLatin1Char(')');
}

TrainIdentifyKey trainLabel(const QString &trainCode, const QString &fromStation, const QString &toStation)
{
    return TrainIdentifyKey(trainCode, fromStation, toStation);
}

} // namespace core
