#ifndef CORE_PROTOCOL_SALETIME_H
#define CORE_PROTOCOL_SALETIME_H

#include <QMap>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

namespace core {

// 起售车站查询的结果：车站代码 → 车站名。
//
// 失效场景：界面拿到的是一份 QVariantMap 的 map 节点，再自己 split(',') 拆成
// "代码,站名"。协议里的分隔与解析规则属于协议层，现在在这里做一次。
struct SaleTimeStations {
    QMap<QString, QString> codeToName;

    bool isEmpty() const { return codeToName.isEmpty(); }

    static SaleTimeStations parse(const QVariantMap &payload)
    {
        SaleTimeStations result;
        const QStringList items = payload.value(QStringLiteral("data")).toStringList();
        for (const QString &item : items) {
            const QStringList parts = item.split(QLatin1Char(','));
            if (parts.size() < 2) {
                continue;
            }
            result.codeToName.insert(parts.at(0), parts.at(1));
        }
        return result;
    }
};

// 全部车站的缓存起售时间：车站代码 → 起售时刻（"HHMM"）。
struct SaleTimeCatalog {
    // 服务端 status：false 表示这次查询本身失败了。
    bool ok = false;
    // 车站代码 → 起售时刻。
    QMap<QString, QString> saleTimeByStationCode;

    bool isEmpty() const { return saleTimeByStationCode.isEmpty(); }

    static SaleTimeCatalog parse(const QVariantMap &payload)
    {
        SaleTimeCatalog result;
        result.ok = payload.value(QStringLiteral("status")).toBool();
        const QVariantList items = payload.value(QStringLiteral("data")).toList();
        for (const QVariant &item : items) {
            const QVariantMap row = item.toMap();
            const QString code = row.value(QStringLiteral("station_telecode")).toString();
            // 同一个车站出现多次时以第一条为准（与既有实现"命中即停"的取法一致）。
            if (!result.saleTimeByStationCode.contains(code)) {
                result.saleTimeByStationCode.insert(code,
                                                    row.value(QStringLiteral("sale_time")).toString());
            }
        }
        return result;
    }
};

// 同城换乘的一条时刻。
struct RelayTimeEntry {
    QString fromStationCode;
    QString toStationCode;
    int relayMinutes = 0;
};

// 同城换乘的时刻表。
struct RelayTimeList {
    QVector<RelayTimeEntry> entries;

    bool isEmpty() const { return entries.isEmpty(); }

    static RelayTimeList parse(const QVariantMap &payload)
    {
        RelayTimeList result;
        const QVariantList items = payload.value(QStringLiteral("data")).toList();
        for (const QVariant &item : items) {
            const QVariantMap row = item.toMap();
            RelayTimeEntry entry;
            entry.fromStationCode = row.value(QStringLiteral("from_station_telecode")).toString();
            entry.toStationCode = row.value(QStringLiteral("to_station_telecode")).toString();
            entry.relayMinutes = row.value(QStringLiteral("relay_time")).toInt();
            result.entries.append(entry);
        }
        return result;
    }
};

} // namespace core

Q_DECLARE_METATYPE(core::SaleTimeStations)
Q_DECLARE_METATYPE(core::SaleTimeCatalog)
Q_DECLARE_METATYPE(core::RelayTimeList)

#endif // CORE_PROTOCOL_SALETIME_H
