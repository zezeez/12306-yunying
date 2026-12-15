#ifndef CORE_DATA_CONFIG_SCHEMA_H
#define CORE_DATA_CONFIG_SCHEMA_H

#include <QList>
#include <QString>
#include <QVariant>

namespace core {

// 配置值的类型。目前只需要这四种，够覆盖全部现有键。
enum class ConfigValueType
{
    Bool,
    Int,
    String,
    StringList,
    // UI 几何/表头/分隔条状态是 QByteArray；仍必须注册键并走 ConfigStore，
    // 否则 view 会各自写 QSettings，键名散落且没有类型校验（F30）。
    ByteArray
};

// 一条配置的声明：键（指向 config_keys.h 里的常量）、类型、默认值。
// defaultValue 为无效 QVariant 表示「默认值随运行时刻变化」（例如候补日期默认是今天），
// 这种情况由调用方在读取时传 fallback。
struct ConfigField
{
    const char *key;
    ConfigValueType type;
    QVariant defaultValue;
};

const QList<ConfigField> &configFields();
const ConfigField *findConfigField(const QString &key);
QString configTypeName(ConfigValueType type);

// 该键的"有效默认值"。静态默认键返回 field.defaultValue；动态默认键
// （候补额外日期：默认当天）返回运行时算出的值，不再让调用方各自拼一遍。
// 无效 QVariant 表示该键确实没有默认值。
QVariant effectiveDefaultValue(const ConfigField &field);

}

#endif // CORE_DATA_CONFIG_SCHEMA_H
