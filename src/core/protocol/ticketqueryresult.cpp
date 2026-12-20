#include "core/protocol/ticketqueryresult.h"

#include "core/domain/train_fields.h"
#include "core/protocol/traininfoparser.h"

#include <QJsonArray>
#include <QJsonObject>

namespace core {

TicketQueryResult TicketQueryResult::parse(const QVariantMap &payload)
{
    TicketQueryResult result;
    result.stationMap = stationCodeMapFromVariantMap(payload.value(QStringLiteral("map")).toMap());

    const QVariantList rawList = payload.value(QStringLiteral("result")).toList();
    if (result.stationMap.isEmpty() || rawList.isEmpty()) {
        return result;
    }

    TrainInfoParseOptions options;
    options.minimumFields = ETRAININFOMAX;
    options.requireTrainCode = true;
    result.trains = TrainInfoParser::parseList(rawList, options);
    return result;
}

TicketQueryResult TicketQueryResult::parseDocument(const QJsonDocument &doc)
{
    TicketQueryResult result;
    const QJsonObject top = doc.object();
    const QJsonObject data = top.value(QStringLiteral("data")).toObject();

    // 站名表：QJsonObject 直接遍历键/值，等价于 stationCodeMapFromVariantMap 的
    // key/value.toString()。
    const QJsonObject stationObj = data.value(QStringLiteral("map")).toObject();
    for (auto it = stationObj.constBegin(); it != stationObj.constEnd(); ++it) {
        result.stationMap.insert(it.key(), it.value().toString());
    }

    // 车次行：QJsonArray 直接取字符串，省去 toVariant() 全树转换。
    QStringList rawLines;
    const QJsonArray resultArray = data.value(QStringLiteral("result")).toArray();
    rawLines.reserve(resultArray.size());
    for (const QJsonValue &value : resultArray) {
        rawLines.append(value.toString());
    }
    if (result.stationMap.isEmpty() || rawLines.isEmpty()) {
        return result;
    }

    TrainInfoParseOptions options;
    options.minimumFields = ETRAININFOMAX;
    options.requireTrainCode = true;
    result.trains = TrainInfoParser::parseStringList(rawLines, options);
    return result;
}

} // namespace core
