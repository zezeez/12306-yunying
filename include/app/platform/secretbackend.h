#ifndef APP_PLATFORM_SECRET_BACKEND_H
#define APP_PLATFORM_SECRET_BACKEND_H

#include <QList>
#include <QString>
#include <QStringList>

namespace app {

// 平台凭据后端：把秘密交给操作系统保管。
//
// 为什么不用一把内置密钥"加密"后落盘：密钥随安装包分发给所有用户，拿到配置文件
// 的任何进程/备份都能解出密码——那不是加密，是编码。审查报告 Medium 第 8 条
// 指的就是这件事。
//
// 三种真实后端：
//   * Windows DPAPI   —— 密文跟着配置文件走，密钥在当前用户的凭据管理器里。
//   * macOS Keychain  —— 明文存钥匙串，配置文件只留条目名。
//   * Linux libsecret —— 明文存 Secret Service，配置文件只留条目名。
//
// 落盘格式统一为 "<前缀><base64(体)>"。前缀是格式的一部分，决定读的时候交给
// 哪个后端——这样一份配置在平台之间迁移时，仍能认出"这是别的平台写的"，
// 并给出"本机没有对应后端"而不是一句乱码。
//
// 找不到任何可用后端时，写入必须失败：宁可让用户每次重新输入密码，也不能
// 退化成一把写死在二进制里的密钥。
class SecretBackend
{
public:
    virtual ~SecretBackend() = default;

    // 后端标识（"dpapi" / "keychain" / "libsecret" / "sm4-legacy"）。
    virtual QString id() const = 0;

    // 写入时用的落盘前缀。
    virtual QString prefix() const = 0;

    // 本机能读出来的落盘前缀。默认只有写入用的那一个；
    // 历史格式需要额外列出（格式升级后仍要能读旧数据）。
    virtual QStringList readablePrefixes() const { return QStringList{prefix()}; }

    // 本机是否可用。不可用时 reason 给出人话原因（没装钥匙串 / 不是本平台…）。
    virtual bool isAvailable(QString *reason = nullptr) const = 0;

    // 只读后端（历史格式）不参与写入。
    virtual bool writable() const { return true; }

    // 是否通过外部命令访问系统钥匙串。这类调用可能等待用户授权，禁止在
    // GUI 线程上同步执行；SecretStore 会把它挪到工作线程。
    virtual bool blocksOnExternalProcess() const { return false; }

    // 明文 → 完整落盘串（含前缀）。失败时 error 给出原因。
    virtual bool protect(QString *out, const QString &key, const QString &plain, QString *error) const = 0;

    // 完整落盘串 → 明文。失败时 error 给出原因。
    virtual bool unprotect(QString *plain, const QString &key, const QString &stored, QString *error) const = 0;

    // 彻底删除系统凭据后端里该键的条目（R2-L8/F22）。默认 no-op 成功：
    // 自包含密文后端（DPAPI）与只读历史后端没有独立条目可删；有外部条目的
    // Keychain / libsecret 必须覆盖为真正的删除命令。
    virtual bool remove(const QString &key, QString *error) const
    {
        (void)key;
        (void)error;
        return true;
    }
};

// 全部已知后端（含本机不可用的），按写入优先级排列。
const QList<const SecretBackend *> &knownSecretBackends();

// 从落盘串认出后端：按 readablePrefixes 前缀匹配；都没有匹配上时，
// 认作历史的无前缀格式。认不出返回 nullptr。
const SecretBackend *secretBackendFor(const QString &stored);

// 本机可写且可用的后端；一个都没有时返回 nullptr（调用方据此拒绝落盘）。
const SecretBackend *writableSecretBackend();

// 仅供测试：覆盖"本机可写后端"的协商结果。传 nullptr 恢复真实协商。
// 生产代码绝不调用；用于在无系统钥匙串的 CI（如 headless Linux）上注入内存
// 假后端，验证落盘格式/往返/并发等编排逻辑，而不依赖 secret-tool/keyring。
void setWritableBackendOverrideForTesting(const SecretBackend *backend);

} // namespace app

#endif // APP_PLATFORM_SECRET_BACKEND_H
