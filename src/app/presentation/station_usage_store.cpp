#include "app/presentation/station_usage_store.h"

#include <QVariantMap>

#include <algorithm>
#include <utility>
#include <vector>

namespace {

constexpr char kUsageKey[] = "stationUsage";

// QSettings 不可拷贝，三元表达式在两个分支间会要求拷贝构造；用按值返回的
// 工厂函数让 C++17 的保证复制消除生效。
QSettings makeSettings(const QString &settingsPath)
{
    if (settingsPath.isEmpty())
    {
        return QSettings();
    }
    return QSettings(settingsPath, QSettings::IniFormat);
}

} // namespace

StationUsageStore::StationUsageStore(const QString& settingsPath)
    : QObject(), m_settings(makeSettings(settingsPath))
{
    const QVariantMap saved = m_settings.value(QString::fromLatin1(kUsageKey)).toMap();
    // 老配置可能比新的条目上限还大：按次数降序保留热门站，长尾直接丢掉，
    // 不把历史包袱带进本轮排序权重。
    std::vector<std::pair<QByteArray, int>> loaded;
    loaded.reserve(size_t(saved.size()));
    for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
        const QByteArray name = it.key().toUtf8();
        const int count = it.value().toInt();
        if (name.isEmpty() || count <= 0)
        {
            continue;
        }
        loaded.emplace_back(name, qMin(count, kMaxCount));
    }
    std::sort(loaded.begin(), loaded.end(),
              [](const std::pair<QByteArray, int> &a, const std::pair<QByteArray, int> &b) {
                  return a.second > b.second;
              });
    if (static_cast<int>(loaded.size()) > kMaxEntries) {
        loaded.resize(size_t(kMaxEntries));
    }
    for (const auto &entry : loaded) {
        m_usage.insert(entry.first, entry.second);
        m_lastUsed.insert(entry.first, ++m_clock);
    }

    // 空闲提交：最后一次选站后 kCommitDelayMs 才写一次盘；连续选站不会
    // 每次都触发全表序列化与 sync()。
    m_commitTimer.setSingleShot(true);
    connect(&m_commitTimer, &QTimer::timeout, this, &StationUsageStore::commitNow);
}

StationUsageStore::~StationUsageStore()
{
    // 正常退出时定时器可能还没到点：析构兜底提交，避免丢掉最后几次选站。
    // 析构默认 noexcept，兜底写盘不得把异常带出析构导致 terminate。
    try {
        commitNow();
    } catch (...) {
        // 保留脏标记：兜底写盘失败不向外抛，退出时最多丢掉最后一次选站记录。
        m_dirty = true;
    }
}

void StationUsageStore::record(const QByteArray &stationNameUtf8)
{
    if (stationNameUtf8.isEmpty())
    {
        return;
    }

    const int next = qMin(m_usage.value(stationNameUtf8, 0) + 1, kMaxCount);
    m_usage.insert(stationNameUtf8, next);
    m_lastUsed.insert(stationNameUtf8, ++m_clock);
    evictIfNeeded();

    m_dirty = true;
    // 每次选站都重启定时器：只有停下来之后才真正落盘。
    m_commitTimer.start(kCommitDelayMs);
}

void StationUsageStore::evictIfNeeded()
{
    while (m_usage.size() > kMaxEntries) {
        QByteArray oldest;
        quint64 oldestTick = 0;
        bool first = true;
        for (auto it = m_usage.cbegin(); it != m_usage.cend(); ++it) {
            const quint64 tick = m_lastUsed.value(it.key(), 0);
            if (first || tick < oldestTick) {
                oldest = it.key();
                oldestTick = tick;
                first = false;
            }
        }
        if (oldest.isEmpty()) {
            return;
        }
        m_usage.remove(oldest);
        m_lastUsed.remove(oldest);
    }
}

void StationUsageStore::clear()
{
    m_commitTimer.stop();
    m_usage.clear();
    m_lastUsed.clear();
    m_clock = 0;
    m_dirty = false;
    m_settings.remove(QString::fromLatin1(kUsageKey));
    m_settings.sync();
}

void StationUsageStore::commitNow()
{
    m_commitTimer.stop();
    if (!m_dirty) {
        return;
    }

    QVariantMap saved;
    for (auto it = m_usage.cbegin(); it != m_usage.cend(); ++it) {
        saved.insert(QString::fromUtf8(it.key()), it.value());
    }
    m_settings.setValue(QString::fromLatin1(kUsageKey), saved);
    m_settings.sync();
    m_dirty = false;
}
