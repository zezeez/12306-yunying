#ifndef CORE_DATA_CONFIG_STORE_H
#define CORE_DATA_CONFIG_STORE_H

#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

#include "core/data/config_schema.h"

namespace core {

// 带 schema 的配置访问器 —— 也是配置的**唯一写入入口**。
//
// 落盘格式仍然是 QSettings（ini/注册表随平台），但键必须先在 configFields() 里声明：
// 写未声明的键会被拒绝并打警告，读未声明的键返回 fallback，类型不符则按声明的类型转换
// 后告警。这样拼错键名不再是「静默读到默认值」，而是一条能看见的警告。
//
// 写入契约（这是显式约定，不再是藏在实现里的副作用）：
//   setValue(key, value)
//     ├─ 按 schema 强制类型
//     ├─ 秘密字段（登录密码、邮箱授权码）在这里加密后落盘，模型里永远只有明文
//     ├─ 写入 QSettings
//     └─ 若键由 ConfigData 持有：同步更新内存模型，并安排一次去抖提交
//        （AppConfig::touch()，默认 300ms 内多次写入只落一次盘、只发布一次快照）
//
// 因此界面侧不需要"改 ConfigData 字段 + 另写一份 ConfigStore"的双写：
// 只调用本类即可，模型与磁盘在同一处更新。批量修改不会触发 N 次全量重载，
// 也不会触发 N 次跨线程快照发布。
//
// syncModel=false 只给 ConfigData::loadFromStore()/saveToStore() 用：
// 那两条路径是在磁盘与模型之间做全量搬运，不能再反过来同步。
class ConfigStore
{
public:
    explicit ConfigStore(bool syncModel = true);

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
    bool m_syncModel;
};

}

#endif // CORE_DATA_CONFIG_STORE_H
