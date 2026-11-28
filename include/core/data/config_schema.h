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
    StringList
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

}

#endif // CORE_DATA_CONFIG_SCHEMA_H
