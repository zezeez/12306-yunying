#include "core/domain/train_description.h"

namespace core {

QString trainLabel(const QString &trainCode, const QString &fromStation, const QString &toStation)
{
    // 站点信息缺失时只保留车次号，避免拼出 "G1 ( 上海虹桥)" 这种半截描述。
    if (fromStation.isEmpty() || toStation.isEmpty())
        return trainCode;
    return trainCode + QStringLiteral(" (") + fromStation + QLatin1Char(' ') + toStation
           + QLatin1Char(')');
}

QString trainLabelMatchPrefix(const QString &trainLabel)
{
    // 左侧车次列表项是 trainLabelWithTime（"G1 (北京南 上海虹桥 08:00-12:30 04:30)"）。
    // 短标签在括号处就结束了，直接拿它加空格做前缀匹配，卡在 ')' 与 ' ' 上必然失败，
    // 于是削掉右括号、补空格，得到的才是长标签的真实前缀。
    QString prefix = trainLabel;
    if (prefix.endsWith(QLatin1Char(')')))
        prefix.chop(1);
    return prefix + QLatin1Char(' ');
}

QString trainLabelWithTime(const QString &trainCode, const QString &fromStation, const QString &toStation,
                           const QString &startTime, const QString &arriveTime, const QString &spendTime)
{
    return trainCode + QStringLiteral(" (") + fromStation + QLatin1Char(' ') + toStation
           + QLatin1Char(' ') + startTime + QLatin1Char('-') + arriveTime
           + QLatin1Char(' ') + spendTime + QLatin1Char(')');
}

} // namespace core
