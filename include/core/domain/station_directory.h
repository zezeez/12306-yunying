#ifndef CORE_DOMAIN_STATION_DIRECTORY_H
#define CORE_DOMAIN_STATION_DIRECTORY_H

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>

// 车站目录里的一条记录。名称/电报码/全拼/简拼都是线上接口的原始字节。
struct StationEntry {
    QByteArray name;
    QByteArray code;
    QByteArray fullPinYin;
    QByteArray simplePinYin;
};

// 解析结果：补全器需要 entries，下单/查询需要 codeByName。
// 解析从 UI widget 里搬出来，界面只消费解析好的值。
struct StationDirectory {
    QHash<QString, QString> codeByName;
    QVector<StationEntry> entries;

    bool isEmpty() const { return entries.isEmpty(); }
    int size() const { return entries.size(); }
};

// 解析 12306 返回的 `@站名|电报码|全拼|简拼@…` 文本。
StationDirectory parseStationDirectory(const QByteArray &nameText);

#endif // CORE_DOMAIN_STATION_DIRECTORY_H
