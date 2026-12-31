#ifndef CORE_PROTOCOL_STATIONCODEMAP_H
#define CORE_PROTOCOL_STATIONCODEMAP_H

#include <QHash>
#include <QString>
#include <QVariantMap>

namespace core {

// 12306 查询响应里的 "map" 节点是「三字码 → 站名」。
// 失效场景：调用方直接拿 QVariantMap 一路 .value(...).toString：
// 键写错只会静默拿到空站名，类型也没人保证。这里收成一张明确类型的表。
using StationCodeMap = QHash<QString, QString>;

inline StationCodeMap stationCodeMapFromVariantMap(const QVariantMap &map)
{
    StationCodeMap result;
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        result.insert(it.key(), it.value().toString());
    }
    return result;
}

} // namespace core

#endif // CORE_PROTOCOL_STATIONCODEMAP_H
