#ifndef APP_PRESENTATION_STATION_USAGE_STORE_H
#define APP_PRESENTATION_STATION_USAGE_STORE_H

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QTimer>

// 用户实际选择过的车站使用次数。单独持久化，不进 ConfigData 绑定表：
// 它是一张按站名索引的计数表，没有对应的配置控件，也让补全排序的偏好
// 与登录/抓票配置互不干扰。
//
// 写入策略：record 只改内存并重启一个空闲定时器；最后一次选站 1 秒后
// 才整表落盘一次，退出时析构再兜底提交。不能每次选站都 sync——那会在
// GUI 线程做全表序列化 + 磁盘同步，输入长站名时会明显卡顿。
class StationUsageStore : public QObject
{
    Q_OBJECT

public:
    // 空路径使用应用默认的 QSettings；测试传临时 ini 文件避免污染用户配置。
    explicit StationUsageStore(const QString& settingsPath = QString());
    ~StationUsageStore() override;

    QHash<QByteArray, int> usage() const { return m_usage; }
    // 只更新内存计数、安排空闲提交；不在 GUI 线程做磁盘同步。
    void record(const QByteArray &stationNameUtf8);
    // 立即把内存计数落盘（退出兜底与测试用）；正常路径由定时器触发。
    void commitNow();
    // 「清除配置」：停掉待提交定时器、清空内存计数并删除已落盘的条目。
    // 该键不走 ConfigService 的 schema，整份 clear 也清不掉它自己的 QSettings，
    // 不清这里的话析构兜底提交会把旧选站记录重新写回磁盘。
    void clear();

    // 累计上限：防止长期使用后计数无限增长，同时保证热门表仍可被反超。
    static constexpr int kMaxCount = 999;
    // 条目上限：站名表有限，历史长尾没必要无限攒着；超出按最久未用淘汰。
    static constexpr int kMaxEntries = 512;
    // 最后一次选站后多久提交。
    static constexpr int kCommitDelayMs = 1000;

private:
    void evictIfNeeded();

    QSettings m_settings;
    QHash<QByteArray, int> m_usage;
    // 单调序号（不是墙上时钟）：同毫秒内的多次 record 也有稳定先后，
    // 保证淘汰结果可复现。
    QHash<QByteArray, quint64> m_lastUsed;
    quint64 m_clock = 0;
    QTimer m_commitTimer;
    bool m_dirty = false;
};

#endif // APP_PRESENTATION_STATION_USAGE_STORE_H
