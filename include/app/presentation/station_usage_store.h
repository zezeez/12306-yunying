#ifndef APP_PRESENTATION_STATION_USAGE_STORE_H
#define APP_PRESENTATION_STATION_USAGE_STORE_H

#include <QByteArray>
#include <QHash>
#include <QSettings>
#include <QString>

// 用户实际选择过的车站使用次数。单独持久化，不进 ConfigData 绑定表：
// 它是一张按站名索引的计数表，没有对应的配置控件，也让补全排序的偏好
// 与登录/抓票配置互不干扰。
class StationUsageStore
{
public:
    // 空路径使用应用默认的 QSettings；测试传临时 ini 文件避免污染用户配置。
    explicit StationUsageStore(const QString& settingsPath = QString());

    QHash<QByteArray, int> usage() const { return m_usage; }
    void record(const QByteArray &stationNameUtf8);

    // 累计上限：防止长期使用后计数无限增长，同时保证热门表仍可被反超。
    static constexpr int kMaxCount = 999;

private:
    QSettings m_settings;
    QHash<QByteArray, int> m_usage;
};

#endif // APP_PRESENTATION_STATION_USAGE_STORE_H
