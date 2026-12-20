#ifndef CORE_PROTOCOL_TICKETQUERYRESULT_H
#define CORE_PROTOCOL_TICKETQUERYRESULT_H

#include "core/protocol/stationcodemap.h"

#include <QJsonDocument>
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
    // 余票查询专用：直接从 QJsonDocument 的 data 节点读取，避免先把整份
    // 响应转成 QVariant 树。语义与 parse() 完全一致（同样的 map/result、
    // 同样的 TrainInfoParseOptions、空数据同样返回空结果）。
    static TicketQueryResult parseDocument(const QJsonDocument &doc);
};

} // namespace core

Q_DECLARE_METATYPE(core::TicketQueryResult)

#endif // CORE_PROTOCOL_TICKETQUERYRESULT_H
