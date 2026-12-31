#ifndef CORE_DATA_CONFIG_STORE_H
#define CORE_DATA_CONFIG_STORE_H

#include <QList>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

#include "core/config/config_schema.h"

namespace core {

// 按 schema 声明的类型归一化磁盘值或调用方传入的值。无效 QVariant 表示
// 无法安全转换：读取时回落默认值，写入时直接拒绝。
// 从 ConfigStore 内部提出来是为了单测 QString 形式的 bool —— QSettings 在
// ini/注册表里把 bool 存成 "true"/"false"，而 QVariant("false").toBool() 是 true。
QVariant coerceConfigValue(const ConfigField &field, const QVariant &value);

// 初始化例外：界面在构建控件时会给控件赋初值，这些信号不应反过来写配置。
// 在这类代码块里构造 ConfigWriteGuard，期间把两条策略明确分开：
//   落盘策略 = 抑制：任何 setValue/remove 都不写磁盘、不安排去抖提交。
//   模型策略 = 尽力：只有模型持有（binding.set 非空）的键才同步内存模型；
//             UI 自管、没有 setter 的键无从同步，又因抑制落盘会彻底消失，
//             因此会 qWarning 显式报告，并用 takeSuppressedWrites() 收集诊断。
//             正常初始化不会写这类键，告警只代表真实的契约违规。
// remove 在 guard 下完整跳过（删除无法只同步模型：默认值随后会被 commit 写回，
// 等于删除失败），同样告警+收集，不再静默丢弃。
// 只影响 syncModel=true 的 ConfigStore，装载/保存（syncModel=false）不受影响。
//
// 带 schema 的配置访问器 —— 也是配置的**唯一写入入口**。
//
// 落盘格式仍然是 QSettings（ini/注册表随平台），但键必须先在 configFields() 里声明：
// 写未声明的键会被拒绝并打警告，读未声明的键返回 fallback，类型不符则按声明的类型转换
// 后告警。这样拼错键名不再是「静默读到默认值」，而是一条能看见的警告。
//
// 秘密字段的编解码只发生在这一层，且只有一条规则：
//   value()  永远返回明文（从磁盘读时内部 decode，guard 期从活模型读本就是明文）
//   setValue 永远接收明文，内部 encode 后落盘；模型里存的一律是明文
// 调用方不需要（也不应该）自己调 SecretStore::unprotect：那会让"记得解"和
// "忘了解"两种代码拿到不同表示。解不开的密文会显式告警并回落默认值。
//
// 写入契约（这是显式约定，不再是藏在实现里的副作用）：
//   setValue(key, value)
//     ├─ 按 schema 强制类型；非 GUI 线程在写盘前直接拒绝（见下）
//     ├─ 秘密字段（登录密码、邮箱授权码）在这里加密后落盘，模型里永远只有明文
//     ├─ 写入 QSettings 并 sync（每次**真实**写入都落盘，即时持久化；值未变、
//     │   writesToDisk=false 或模型在嵌套循环被改写时不写盘，也就不 sync）
//     └─ 若键由 ConfigData 持有：同步更新内存模型，并安排一次去抖提交
//        （AppConfig::touch()，300ms 内多次写入只触发一次 commitNow：
//          一次整份 saveToStore + 一次快照发布；不保证"只写一次磁盘"）
//
// 非 GUI 线程禁止写配置：QSettings 写了而模型没同步，下次整份提交会用模型覆盖磁盘，
// 写入会静默丢失。这里在写盘前显式拒绝并告警，而不是写完再返回 false。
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

    // 初始化保护：构造期间不把控件信号触发的写入落到磁盘。
    // 只影响 syncModel=true 的 ConfigStore，装载/保存不受影响。
    class ConfigWriteGuard
    {
    public:
        ConfigWriteGuard();
        ~ConfigWriteGuard();
        ConfigWriteGuard(const ConfigWriteGuard &) = delete;
        ConfigWriteGuard &operator=(const ConfigWriteGuard &) = delete;
    };

    // 读：已写入的值优先，其次是 schema 默认值，最后是 fallback。
    QVariant value(const QString &key, const QVariant &fallback = QVariant()) const;

    void setValue(const QString &key, const QVariant &value);
    bool contains(const QString &key) const;
    void remove(const QString &key);
    // 清除全部已写入的持久化配置：逐个 schema 键走 remove()，模型同步退回默认值。
    void clearAll();
    void sync();

    // 测试用：打开后 value() 会记下读过的键，takeTrackedKeys() 取走并清空。
    // 用来发现「schema 声明了键、loadFromStore() 却漏读」这种只有运行时才看得见的漂移。
    static void setReadTrackingEnabled(bool enabled);
    static QStringList takeTrackedKeys();

    // guard 期间被抑制的写入：既不落盘、又无处同步模型的 setValue/remove 会被记录。
    // 只用于诊断/断言，guard 结束后不重放——这些值多来自控件初始化，重放会覆盖磁盘现值。
    struct SuppressedWrite
    {
        enum class Op { Set, Remove };
        QString key;
        Op op = Op::Set;
    };
    static QList<SuppressedWrite> takeSuppressedWrites();

    // 本次运行中解密失败的秘密键。
    //
    // 这些键在磁盘上仍是（解不开的）密文：换用户、换机器、DPAPI 主体变了、
    // 数据损坏都会走到这里。它们的原密文必须原样保留——整份提交既不能把它们
    // 当成"没设置过"删掉，也不能用默认值盖掉：那会让用户搬回原机器时再也
    // 拿不回原凭据，而且没有第二次机会。
    //
    // 列表是进程级的：saveToStore() 会新建一个 Store，实例级成员看不到别的
    // 实例读出来的失败。
    static bool isUndecodableSecret(const QString &key);

    // 用户重新给了凭据后解除标记：这个键不再"解不开"，整份提交会照常写它。
    static void clearUndecodableSecret(const QString &key);

private:
    mutable QSettings m_settings;
    bool m_syncModel;
};

}

#endif // CORE_DATA_CONFIG_STORE_H
