#ifndef CORE_PROTOCOL_STOPSTATION_H
#define CORE_PROTOCOL_STOPSTATION_H

#include <QMetaType>
#include <QString>
#include <QVariantMap>
#include <QVector>

namespace core {

// 经停站表里的一行。
struct StopStationRow {
    QString stationNo;    // 站序
    QString stationName;  // 站名
    QString arriveTime;   // 到站时间
    QString startTime;    // 出站时间
    QString stopoverTime; // 停靠时间
};

// 一次经停站查询的结果。
//
// 协议里的 data 是 { data: [ { station_no, station_name, ..., station_train_code, ... } ] }：
// 第一行还带车次号、起讫站、车种与空调标记。解析只在这里做一次，界面不再摸字符串键。
struct StopStationTable {
    QString trainCode;       // 车次号
    QString startStationName; // 始发站
    QString endStationName;   // 终到站
    QString trainClassName;   // 车种
    // 是否为有空调列车（协议里的 service_type 为 "0" 表示无空调）。
    bool airConditioned = true;

    QVector<StopStationRow> rows;

    bool isEmpty() const { return rows.isEmpty(); }

    // 服务端回包 → 表格。
    static StopStationTable parse(const QVariantMap &payload)
    {
        StopStationTable table;
        // 协议形状：{ data: { data: [ 行... ] } }。
        const QVariantList rows = payload.value(QStringLiteral("data"))
                                      .toMap()
                                      .value(QStringLiteral("data"))
                                      .toList();
        for (const QVariant &item : rows) {
            const QVariantMap row = item.toMap();
            if (table.rows.isEmpty()) {
                // 首行另带车次号、起讫站、车种与空调标记。
                table.trainCode = row.value(QStringLiteral("station_train_code")).toString();
                table.startStationName = row.value(QStringLiteral("start_station_name")).toString();
                table.endStationName = row.value(QStringLiteral("end_station_name")).toString();
                table.trainClassName = row.value(QStringLiteral("train_class_name")).toString();
                table.airConditioned =
                    row.value(QStringLiteral("service_type")).toString() != QLatin1String("0");
            }
            StopStationRow parsed;
            parsed.stationNo = row.value(QStringLiteral("station_no")).toString();
            parsed.stationName = row.value(QStringLiteral("station_name")).toString();
            parsed.arriveTime = row.value(QStringLiteral("arrive_time")).toString();
            parsed.startTime = row.value(QStringLiteral("start_time")).toString();
            parsed.stopoverTime = row.value(QStringLiteral("stopover_time")).toString();
            table.rows.append(parsed);
        }
        return table;
    }
};

} // namespace core

Q_DECLARE_METATYPE(core::StopStationTable)

#endif // CORE_PROTOCOL_STOPSTATION_H
