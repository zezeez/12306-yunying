#ifndef CORE_PROTOCOL_TICKETQUERYRESULT_H
#define CORE_PROTOCOL_TICKETQUERYRESULT_H

#include "core/protocol/stationcodemap.h"

#include <QMetaType>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

namespace core {

// 一次余票查询的完整结果：站名表 + 已按协议解析好的车次行。
// 解析只在这里做一次（net 层收到响应时），界面侧不再摸 "map"/"result" 这类字符串键，
// 也不再各自决定 TrainInfoParseOptions。
struct TicketQueryResult {
    StationCodeMap stationMap;   // 三字码 → 站名
    QVector<QStringList> trains; // 按 ETRAININFOMAX 解析后的余票行

    bool isEmpty() const { return trains.isEmpty(); }

    // payload 是服务器响应里的 data 节点（含 map 与 result）。
    static TicketQueryResult parse(const QVariantMap &payload);
};

} // namespace core

Q_DECLARE_METATYPE(core::TicketQueryResult)

#endif // CORE_PROTOCOL_TICKETQUERYRESULT_H
