#include "core/data/config_store.h"

#include <QDebug>

#include "core/data/appconfig.h"
#include "core/data/config_keys.h"
#include "core/domain/literals.h"

namespace core {

namespace {

bool gTrackReads = false;
QStringList gTrackedKeys;

QVariant coerceToFieldType(const ConfigField &field, const QVariant &value)
{
    switch (field.type) {
    case ConfigValueType::Bool:
        if (value.typeId() == QMetaType::Bool) {
            return value;
        }
        // 0/1 是 bool 的常见写法（QCheckBox 的历史代码里有 int checked），静默接受。
        if (value.typeId() == QMetaType::Int || value.typeId() == QMetaType::UInt) {
            return value.toInt() != 0;
        }
        if (value.canConvert<bool>()) {
            qWarning() << "config" << field.key << "expects bool, got" << value.typeName()
                       << "-coerced to" << value.toBool();
            return value.toBool();
        }
        break;
    case ConfigValueType::Int:
        if (value.typeId() == QMetaType::Int) {
            return value;
        }
        if (value.typeId() == QMetaType::QString) {
            const QString text = value.toString();
            if (text.isEmpty()) {
                // 空串按 0 处理，不算错。
                return 0;
            }
            bool ok = false;
            const int parsed = text.toInt(&ok);
            if (ok) {
                return parsed;
            }
            // "abc".toInt() 也是 0，旧实现会把坏配置静默当成 0；这里交给外层
            // 忽略这次读取并回退默认值。
            qWarning() << "config" << field.key << "expects int, got non-numeric string"
                       << text << "-ignored";
            return QVariant();
        }
        if (value.canConvert<int>()) {
            qWarning() << "config" << field.key << "expects int, got" << value.typeName()
                       << "-coerced to" << value.toInt();
            return value.toInt();
        }
        break;
    case ConfigValueType::String:
        if (value.typeId() == QMetaType::QString) {
            return value;
        }
        if (value.canConvert<QString>()) {
            return value.toString();
        }
        break;
    case ConfigValueType::StringList:
        if (value.typeId() == QMetaType::QStringList) {
            return value;
        }
        // QList<QString> 与 QStringList 在 Qt6 是同一种容器，静默接受。
        if (value.canConvert<QStringList>()) {
            return value.toStringList();
        }
        break;
    }
    qWarning() << "config" << field.key << "cannot be converted to" << configTypeName(field.type)
               << "-ignored";
    return QVariant();
}

}

ConfigStore::ConfigStore() = default;

QVariant ConfigStore::value(const QString &key, const QVariant &fallback) const
{
    if (gTrackReads) {
        gTrackedKeys.append(key);
    }
    const ConfigField *field = findConfigField(key);
    if (!field) {
        qWarning() << "config key" << key << "is not declared in configFields() -read ignored";
        return fallback;
    }
    if (m_settings.contains(key)) {
        const QVariant coerced = coerceToFieldType(*field, m_settings.value(key));
        if (coerced.isValid()) {
            return coerced;
        }
    }
    if (field->defaultValue.isValid()) {
        return field->defaultValue;
    }
    return fallback;
}

void ConfigStore::setValue(const QString &key, const QVariant &value)
{
    const ConfigField *field = findConfigField(key);
    if (!field) {
        qWarning() << "config key" << key << "is not declared in configFields() -write refused";
        return;
    }
    const QVariant coerced = coerceToFieldType(*field, value);
    if (!coerced.isValid()) {
        return;
    }
    m_settings.setValue(key, coerced);
    // 让内存活配置立刻跟上：写入只经过这里，界面就不再需要双写。
    m_settings.sync();
    AppConfig::notifyStoreWrite();
}

bool ConfigStore::contains(const QString &key) const
{
    return m_settings.contains(key);
}

void ConfigStore::remove(const QString &key)
{
    m_settings.remove(key);
}

void ConfigStore::sync()
{
    m_settings.sync();
}

void ConfigStore::setReadTrackingEnabled(bool enabled)
{
    gTrackReads = enabled;
    if (!enabled) {
        gTrackedKeys.clear();
    }
}

QStringList ConfigStore::takeTrackedKeys()
{
    QStringList keys = gTrackedKeys;
    keys.removeDuplicates();
    gTrackedKeys.clear();
    return keys;
}

}
