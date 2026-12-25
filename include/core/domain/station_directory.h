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

// 站名→三字码的解析结果。目录是异步加载的："目录还没到"和"目录里有但没这个站名"
// 是两件完全不同的事——前者是启动时序，不能报成用户的输入错误。
enum class StationCodeStatus {
    Empty,             // 输入为空：用户还没填站名，不是目录问题
    DirectoryNotReady, // 目录尚未加载完成，解析结果不可信
    Found,             // 找到站名，code 有效
    Missing,           // 目录已就绪，但确实没有这个站名
};

struct StationCodeResolution {
    StationCodeStatus status;
    QString code;
};

// 在一次解析里同时回答"目录是否就绪"与"站名是否存在"。
// 空目录一律返回 DirectoryNotReady，避免把合法的站名误报为不存在。
StationCodeResolution resolveStationCode(const StationDirectory &dir, const QString &name);

// 解析 12306 返回的 `@站名|电报码|全拼|简拼@…` 文本。
StationDirectory parseStationDirectory(const QByteArray &nameText);

#endif // CORE_DOMAIN_STATION_DIRECTORY_H
