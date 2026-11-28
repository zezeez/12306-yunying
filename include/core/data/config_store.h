#ifndef CORE_DATA_CONFIG_STORE_H
#define CORE_DATA_CONFIG_STORE_H

#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

#include "core/data/config_schema.h"

namespace core {

// 带 schema 的配置访问器。
//
// 落盘格式仍然是 QSettings（ini/注册表随平台），但键必须先在 configFields() 里声明：
// 写未声明的键会被拒绝并打警告，读未声明的键返回 fallback，类型不符则按声明的类型转换
// 后告警。这样拼错键名不再是「静默读到默认值」，而是一条能看见的警告。
class ConfigStore
{
public:
    ConfigStore();

    // 读：已写入的值优先，其次是 schema 默认值，最后是 fallback。
    QVariant value(const QString &key, const QVariant &fallback = QVariant()) const;

    void setValue(const QString &key, const QVariant &value);
    bool contains(const QString &key) const;
    void remove(const QString &key);
    void sync();

    // 测试用：打开后 value() 会记下读过的键，takeTrackedKeys() 取走并清空。
    // 用来发现「schema 声明了键、loadFromStore() 却漏读」这种只有运行时才看得见的漂移。
    static void setReadTrackingEnabled(bool enabled);
    static QStringList takeTrackedKeys();

private:
    mutable QSettings m_settings;
};

}

#endif // CORE_DATA_CONFIG_STORE_H
