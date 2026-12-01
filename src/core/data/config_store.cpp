#include "core/data/config_store.h"

#include <QDebug>

#include "core/data/appconfig.h"
#include "core/data/config_bindings.h"
#include "core/data/config_keys.h"
#include "core/data/secret_codec.h"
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
        if (value.typeId() == QMetaType::QString) {
            // 老版本把列表写成逗号分隔的一个字符串（例如收件人）。读取时升级成列表，
            // 下一次保存自然写成 QStringList；否则类型不匹配会被整条丢弃。
            QStringList list;
            const QStringList raw = value.toString().split(QLatin1Char(','));
            for (const QString &item : raw) {
                const QString trimmed = item.trimmed();
                if (!trimmed.isEmpty()) {
                    list.append(trimmed);
                }
            }
            return list;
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

ConfigStore::ConfigStore(bool syncModel)
    : m_syncModel(syncModel)
{
}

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
    const ConfigBinding *binding = findConfigBinding(key);
    // 秘密字段在持久化层加密：模型与调用方看到的都是明文，磁盘上只有密文。
    const QVariant onDisk =
        (binding != nullptr && binding->secret) ? QVariant(protectSecret(coerced.toString())) : coerced;
    m_settings.setValue(key, onDisk);

    // 写入即同步模型 + 去抖提交（见头文件里的写入契约）。这条路径不再触发
    // 整份配置重载，也不会每次写入都发布一份新快照。
    if (m_syncModel && AppConfig::noteExternalWrite(key, coerced)) {
        return;
    }
    // 没有 AppConfig（单测直接构造 ConfigStore）时立刻落盘，省得调用方还要 sync()。
    m_settings.sync();
}

bool ConfigStore::contains(const QString &key) const
{
    return m_settings.contains(key);
}

void ConfigStore::remove(const QString &key)
{
    m_settings.remove(key);
    if (!m_syncModel) {
        return;
    }
    // 删除也是"对模型的写入"：把模型里的对应字段退回 schema 默认值，
    // 否则退出时的整份提交会把刚删掉的秘密又写回磁盘。
    const ConfigField *field = findConfigField(key);
    if (field != nullptr) {
        AppConfig::noteExternalWrite(key, field->defaultValue);
    }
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
