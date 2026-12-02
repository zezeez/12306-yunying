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
// ConfigWriteGuard 的嵌套计数：同一界面初始化块里可能套多个 guard。
thread_local int gSuspendedWrites = 0;
// guard 期间被抑制的写入（见 config_store.h 的 SuppressedWrite）：诊断用，不重放。
thread_local QList<ConfigStore::SuppressedWrite> gSuppressedWrites;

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

ConfigStore::ConfigWriteGuard::ConfigWriteGuard()
{
    ++gSuspendedWrites;
}

ConfigStore::ConfigWriteGuard::~ConfigWriteGuard()
{
    --gSuspendedWrites;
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
    if (m_syncModel && gSuspendedWrites > 0 && AppConfig::instanceExists()) {
        // 初始化期间回填控件应以活模型为准：磁盘上可能有尚未提交的旧值，
        // 从磁盘读出来再写回模型会把用户刚改的设置覆盖掉。
        // 模型不持有的键（例如界面自管的已选席别）仍回落到磁盘。
        // 活模型里秘密字段一律是明文，这里直接返回，不能再解一次。
        const QVariant fromModel = AppConfig::instance().data().value(key);
        if (fromModel.isValid()) {
            return fromModel;
        }
    }
    if (m_settings.contains(key)) {
        QVariant stored = m_settings.value(key);
        const ConfigBinding *binding = findConfigBinding(key);
        if (binding != nullptr && binding->secret) {
            // 秘密字段：磁盘上只有密文，编解码只在持久化层做这一次。
            // value() 对外永远返回模型明文，调用方不需要（也不应该）自己解密。
            const auto decoded = decodeSecret(stored.toString());
            if (!decoded.ok) {
                // 解密失败必须显式报错并回落默认值：不能把密文/乱码静默当成
                // "没设置密码"或"密码错误"交给调用方，更不能让旧密文被写回去。
                qWarning() << "config secret" << key
                           << "failed to decode - falling back to default";
                stored = QVariant(); // 作废这一份，落到下面的 default/fallback
            } else {
                stored = QVariant(decoded.value);
            }
        }
        if (stored.isValid()) {
            const QVariant coerced = coerceToFieldType(*field, stored);
            if (coerced.isValid()) {
                return coerced;
            }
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
    if (m_syncModel && gSuspendedWrites > 0) {
        // 两条策略在这里显式分开，不再把 noteExternalWrite 的返回值当耳旁风：
        //   落盘策略 = 抑制（guard 的硬约束，任何键都不写磁盘、不安排提交）
        //   模型策略 = 只有模型持有（有 setter）的键才同步；UI 自管的键无处同步
        const ConfigBinding *binding = findConfigBinding(key);
        if (binding != nullptr && binding->set != nullptr) {
            AppConfig::noteExternalWrite(key, coerced, /*scheduleCommit=*/false);
        } else {
            // 既不落盘、又没有模型可同步 → 这次写入会彻底消失。
            // 静默吞掉正是要修的行为：显式告警并收集，让调用方/测试能看见。
            qWarning() << "config key" << key
                       << "is not model-owned - write suppressed inside ConfigWriteGuard";
            gSuppressedWrites.append(ConfigStore::SuppressedWrite{
                key, ConfigStore::SuppressedWrite::Op::Set });
        }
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
    // 删除没法只"同步模型不落盘"：模型退回默认值后，下次 commit 会把默认值写回磁盘，
    // 等于删除失败。所以 guard 下完整跳过，但不再静默——显式告警并收集供诊断。
    if (m_syncModel && gSuspendedWrites > 0) {
        qWarning() << "config key" << key
                   << "remove suppressed inside ConfigWriteGuard";
        gSuppressedWrites.append(ConfigStore::SuppressedWrite{
            key, ConfigStore::SuppressedWrite::Op::Remove });
        return;
    }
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

QList<ConfigStore::SuppressedWrite> ConfigStore::takeSuppressedWrites()
{
    QList<SuppressedWrite> writes = gSuppressedWrites;
    gSuppressedWrites.clear();
    return writes;
}

}
