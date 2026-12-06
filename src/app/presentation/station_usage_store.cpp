#include "app/presentation/station_usage_store.h"

#include <QVariantMap>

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

StationUsageStore::StationUsageStore(const QString& settingsPath) : m_settings(makeSettings(settingsPath))
{
    const QVariantMap saved = m_settings.value(QString::fromLatin1(kUsageKey)).toMap();
    for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
        const QByteArray name = it.key().toUtf8();
        const int count = it.value().toInt();
        if (name.isEmpty() || count <= 0)
        {
            continue;
        }
        m_usage.insert(name, qMin(count, kMaxCount));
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

    QVariantMap saved;
    for (auto it = m_usage.cbegin(); it != m_usage.cend(); ++it) {
        saved.insert(QString::fromUtf8(it.key()), it.value());
    }
    m_settings.setValue(QString::fromLatin1(kUsageKey), saved);
    m_settings.sync();
}
