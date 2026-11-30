#include "core/protocol/ticketqueryresult.h"

#include "core/domain/train_fields.h"
#include "core/protocol/traininfoparser.h"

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

} // namespace core
