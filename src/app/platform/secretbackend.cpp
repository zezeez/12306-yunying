#include "app/platform/secretbackend.h"

#include <QByteArray>
#include <QProcess>
#include <QStandardPaths>

#include "core/protocol/sm4key.h"
#include "lib/sm4/include/sm4.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

namespace app {

namespace {

// 钥匙串里的服务名：所有条目归在一个服务下，靠条目名区分。
const char kServiceName[] = "yunying";

// 外部命令的超时。凭据保管是本地操作，不该让界面等太久。
constexpr int kStartTimeoutMs = 5000;
constexpr int kFinishTimeoutMs = 15000;

// ---------------------------------------------------------------------------
// Windows：DPAPI
//
// CryptProtectData 以当前登录用户为作用域：别的用户、别的机器都解不开。
// CRYPTPROTECT_LOCAL_MACHINE 故意不加——那会让同机任意进程都能解。
// ---------------------------------------------------------------------------
#ifdef Q_OS_WIN
QByteArray dpapiProtect(const QByteArray &plain)
{
    DATA_BLOB in;
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(plain.data()));
    in.cbData = static_cast<DWORD>(plain.size());

    DATA_BLOB out;
    out.pbData = nullptr;
    out.cbData = 0;
    if (!CryptProtectData(&in, L"yunying-secret", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return QByteArray();
    }
    const QByteArray result(reinterpret_cast<const char *>(out.pbData),
                            static_cast<int>(out.cbData));
    LocalFree(out.pbData);
    return result;
}

QByteArray dpapiUnprotect(const QByteArray &blob)
{
    DATA_BLOB in;
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(blob.data()));
    in.cbData = static_cast<DWORD>(blob.size());

    DATA_BLOB out;
    out.pbData = nullptr;
    out.cbData = 0;
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return QByteArray();
    }
    const QByteArray result(reinterpret_cast<const char *>(out.pbData),
                            static_cast<int>(out.cbData));
    LocalFree(out.pbData);
    return result;
}

class DpapiBackend : public SecretBackend
{
public:
    QString id() const override { return QStringLiteral("dpapi"); }

    // v2 是新写入的格式：base64(DPAPI(明文))。
    QString prefix() const override { return QStringLiteral("dpapi:v2:"); }

    QStringList readablePrefixes() const override
    {
        // v1 是历史格式 base64(DPAPI(SM4(明文)))，仍然读；写入统一升级到 v2。
        return QStringList{QStringLiteral("dpapi:v2:"), QStringLiteral("dpapi:v1:")};
    }

    bool isAvailable(QString *reason = nullptr) const override
    {
        // DPAPI 是系统组件，失败只会在具体调用时出现。
        Q_UNUSED(reason)
        return true;
    }

    bool protect(QString *out, const QString &key, const QString &plain, QString *error) const override
    {
        Q_UNUSED(key)
        const QByteArray blob = dpapiProtect(plain.toUtf8());
        if (blob.isEmpty()) {
            if (error) {
                *error = QStringLiteral("Windows DPAPI 加密失败，无法保存凭据");
            }
            return false;
        }
        *out = prefix() + QString::fromLatin1(blob.toBase64());
        return true;
    }

    bool unprotect(QString *plain, const QString &key, const QString &stored, QString *error) const override
    {
        Q_UNUSED(key)
        QString used = QStringLiteral("dpapi:v2:");
        if (stored.startsWith(QStringLiteral("dpapi:v1:"))) {
            used = QStringLiteral("dpapi:v1:");
        } else if (!stored.startsWith(used)) {
            if (error) {
                *error = QStringLiteral("凭据记录格式不正确");
            }
            return false;
        }
        const QByteArray blob = QByteArray::fromBase64(stored.mid(used.size()).toLatin1());
        if (blob.isEmpty()) {
            if (error) {
                *error = QStringLiteral("凭据记录已损坏");
            }
            return false;
        }
        const QByteArray decrypted = dpapiUnprotect(blob);
        if (decrypted.isEmpty()) {
            // 换用户、换机器、数据损坏都会走到这里。
            if (error) {
                *error = QStringLiteral("Windows DPAPI 无法解密这条凭据"
                                        "（用户或机器不同，或数据已损坏）");
            }
            return false;
        }
        QString value = QString::fromUtf8(decrypted);
        if (used == QStringLiteral("dpapi:v1:")) {
            // 历史格式在 DPAPI 里面还裹了一层 SM4，要再解一次。
            value = sm4_decrypt_ecb(value, SM4_KEY_SECRET);
            if (value.isEmpty()) {
                if (error) {
                    *error = QStringLiteral("历史格式的凭据无法解密");
                }
                return false;
            }
        }
        *plain = value;
        return true;
    }
};

const DpapiBackend gDpapiBackend;
#endif // Q_OS_WIN

// ---------------------------------------------------------------------------
// macOS：Keychain
//
// 明文存进登录钥匙串，配置文件里只留条目名（base64 后的配置键名）。
// 通过系统自带的 security 命令访问，不链接 Security.framework：
// 命令行接口在所有 macOS 版本上都在，行为也稳定。
//
// 密码不经过进程参数：security 的 -w 放在命令末尾且不带值时，它从标准输入
// 读密码——密码因此不会出现在 ps 输出里。
// ---------------------------------------------------------------------------
#ifdef Q_OS_MACOS
class KeychainBackend : public SecretBackend
{
public:
    QString id() const override { return QStringLiteral("keychain"); }
    QString prefix() const override { return QStringLiteral("keychain:v1:"); }
    bool blocksOnExternalProcess() const override { return true; }

    bool isAvailable(QString *reason = nullptr) const override
    {
        if (QStandardPaths::findExecutable(QStringLiteral("security")).isEmpty()) {
            if (reason) {
                *reason = QStringLiteral("系统命令 security 不可用，无法使用 macOS 钥匙串");
            }
            return false;
        }
        return true;
    }

    bool protect(QString *out, const QString &key, const QString &plain, QString *error) const override
    {
        QProcess process;
        process.start(QStringLiteral("security"),
                      QStringList{QStringLiteral("add-generic-password"), QStringLiteral("-U"),
                                  QStringLiteral("-a"), key,
                                  QStringLiteral("-s"), QString::fromLatin1(kServiceName),
                                  QStringLiteral("-w")});
        if (!process.waitForStarted(kStartTimeoutMs)) {
            if (error) {
                *error = QStringLiteral("无法启动 security 命令");
            }
            return false;
        }
        process.write(plain.toUtf8());
        process.closeWriteChannel();
        if (!process.waitForFinished(kFinishTimeoutMs)) {
            process.kill();
            process.waitForFinished(2000);
            if (error) {
                *error = QStringLiteral("写入 macOS 钥匙串超时");
            }
            return false;
        }
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            if (error) {
                *error = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
                if (error->isEmpty()) {
                    *error = QStringLiteral("写入 macOS 钥匙串失败");
                }
            }
            return false;
        }
        // 配置里只留条目名，明文留在钥匙串。
        *out = prefix() + QString::fromLatin1(key.toUtf8().toBase64());
        return true;
    }

    bool unprotect(QString *plain, const QString &key, const QString &stored, QString *error) const override
    {
        Q_UNUSED(key)
        if (!stored.startsWith(prefix())) {
            if (error) {
                *error = QStringLiteral("凭据记录格式不正确");
            }
            return false;
        }
        const QString entry = QString::fromUtf8(QByteArray::fromBase64(stored.mid(prefix().size()).toLatin1()));
        if (entry.isEmpty()) {
            if (error) {
                *error = QStringLiteral("凭据记录已损坏");
            }
            return false;
        }
        QProcess process;
        process.start(QStringLiteral("security"),
                      QStringList{QStringLiteral("find-generic-password"),
                                  QStringLiteral("-a"), entry,
                                  QStringLiteral("-s"), QString::fromLatin1(kServiceName),
                                  QStringLiteral("-w")});
        if (!process.waitForStarted(kStartTimeoutMs)) {
            if (error) {
                *error = QStringLiteral("无法启动 security 命令");
            }
            return false;
        }
        if (!process.waitForFinished(kFinishTimeoutMs)) {
            process.kill();
            process.waitForFinished(2000);
            if (error) {
                *error = QStringLiteral("读取 macOS 钥匙串超时");
            }
            return false;
        }
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            // 条目不存在（换机器、换用户）也会走到这里。
            if (error) {
                *error = QStringLiteral("macOS 钥匙串里没有这条凭据");
            }
            return false;
        }
        QString value = QString::fromUtf8(process.readAllStandardOutput());
        while (value.endsWith(QLatin1Char('\n')) || value.endsWith(QLatin1Char('\r'))) {
            value.chop(1);
        }
        if (value.isEmpty()) {
            if (error) {
                *error = QStringLiteral("macOS 钥匙串里没有这条凭据");
            }
            return false;
        }
        *plain = value;
        return true;
    }

    bool remove(const QString &key, QString *error) const override
    {
        QProcess process;
        process.start(QStringLiteral("security"),
                      QStringList{QStringLiteral("delete-generic-password"),
                                  QStringLiteral("-a"), key,
                                  QStringLiteral("-s"), QString::fromLatin1(kServiceName)});
        if (!process.waitForStarted(kStartTimeoutMs)) {
            if (error) {
                *error = QStringLiteral("无法启动 security 命令");
            }
            return false;
        }
        if (!process.waitForFinished(kFinishTimeoutMs)) {
            process.kill();
            process.waitForFinished(2000);
            if (error) {
                *error = QStringLiteral("删除 macOS 钥匙串条目超时");
            }
            return false;
        }
        // 条目不存在（secNotFound）= 已经删除，按幂等成功处理。
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            const QByteArray err = process.readAllStandardError();
            if (!err.contains("SecKeychainSearchCopyNext") && !err.contains("not found")) {
                if (error) {
                    *error = QStringLiteral("删除 macOS 钥匙串条目失败");
                }
                return false;
            }
        }
        return true;
    }
};

const KeychainBackend gKeychainBackend;
#endif // Q_OS_MACOS

// ---------------------------------------------------------------------------
// Linux：Secret Service（libsecret）
//
// 明文存进 Secret Service，配置文件里只留条目名。通过系统命令 secret-tool
// 访问，不直接链接 libsecret：命令在有桌面环境的发行版上都有，行为稳定。
//
// 密码从标准输入传给 secret-tool，不经过进程参数。
// ---------------------------------------------------------------------------
#ifdef Q_OS_LINUX
class LibsecretBackend : public SecretBackend
{
public:
    QString id() const override { return QStringLiteral("libsecret"); }
    QString prefix() const override { return QStringLiteral("libsecret:v1:"); }
    bool blocksOnExternalProcess() const override { return true; }

    bool isAvailable(QString *reason = nullptr) const override
    {
        if (QStandardPaths::findExecutable(QStringLiteral("secret-tool")).isEmpty()) {
            if (reason) {
                *reason = QStringLiteral("系统命令 secret-tool 不可用，无法使用 Secret Service");
            }
            return false;
        }
        return true;
    }

    bool protect(QString *out, const QString &key, const QString &plain, QString *error) const override
    {
        QProcess process;
        process.start(QStringLiteral("secret-tool"),
                      QStringList{QStringLiteral("store"),
                                  QStringLiteral("--label=yunying"),
                                  QStringLiteral("service"), QString::fromLatin1(kServiceName),
                                  QStringLiteral("account"), key});
        if (!process.waitForStarted(kStartTimeoutMs)) {
            if (error) {
                *error = QStringLiteral("无法启动 secret-tool 命令");
            }
            return false;
        }
        process.write(plain.toUtf8());
        process.closeWriteChannel();
        if (!process.waitForFinished(kFinishTimeoutMs)) {
            process.kill();
            process.waitForFinished(2000);
            if (error) {
                *error = QStringLiteral("写入 Secret Service 超时");
            }
            return false;
        }
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            if (error) {
                *error = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
                if (error->isEmpty()) {
                    *error = QStringLiteral("写入 Secret Service 失败"
                                            "（可能没有运行密钥服务守护进程）");
                }
            }
            return false;
        }
        *out = prefix() + QString::fromLatin1(key.toUtf8().toBase64());
        return true;
    }

    bool unprotect(QString *plain, const QString &key, const QString &stored, QString *error) const override
    {
        Q_UNUSED(key)
        if (!stored.startsWith(prefix())) {
            if (error) {
                *error = QStringLiteral("凭据记录格式不正确");
            }
            return false;
        }
        const QString entry = QString::fromUtf8(QByteArray::fromBase64(stored.mid(prefix().size()).toLatin1()));
        if (entry.isEmpty()) {
            if (error) {
                *error = QStringLiteral("凭据记录已损坏");
            }
            return false;
        }
        QProcess process;
        process.start(QStringLiteral("secret-tool"),
                      QStringList{QStringLiteral("lookup"),
                                  QStringLiteral("service"), QString::fromLatin1(kServiceName),
                                  QStringLiteral("account"), entry});
        if (!process.waitForStarted(kStartTimeoutMs)) {
            if (error) {
                *error = QStringLiteral("无法启动 secret-tool 命令");
            }
            return false;
        }
        if (!process.waitForFinished(kFinishTimeoutMs)) {
            process.kill();
            process.waitForFinished(2000);
            if (error) {
                *error = QStringLiteral("读取 Secret Service 超时");
            }
            return false;
        }
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            if (error) {
                *error = QStringLiteral("Secret Service 里没有这条凭据");
            }
            return false;
        }
        QString value = QString::fromUtf8(process.readAllStandardOutput());
        while (value.endsWith(QLatin1Char('\n')) || value.endsWith(QLatin1Char('\r'))) {
            value.chop(1);
        }
        if (value.isEmpty()) {
            if (error) {
                *error = QStringLiteral("Secret Service 里没有这条凭据");
            }
            return false;
        }
        *plain = value;
        return true;
    }

    bool remove(const QString &key, QString *error) const override
    {
        QProcess process;
        process.start(QStringLiteral("secret-tool"),
                      QStringList{QStringLiteral("clear"),
                                  QStringLiteral("service"), QString::fromLatin1(kServiceName),
                                  QStringLiteral("account"), key});
        if (!process.waitForStarted(kStartTimeoutMs)) {
            if (error) {
                *error = QStringLiteral("无法启动 secret-tool 命令");
            }
            return false;
        }
        if (!process.waitForFinished(kFinishTimeoutMs)) {
            process.kill();
            process.waitForFinished(2000);
            if (error) {
                *error = QStringLiteral("删除 Secret Service 条目超时");
            }
            return false;
        }
        // secret-tool clear 对不存在的条目返回 0（幂等），非零时视为失败。
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            if (error) {
                *error = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
                if (error->isEmpty()) {
                    *error = QStringLiteral("删除 Secret Service 条目失败");
                }
            }
            return false;
        }
        return true;
    }
};

const LibsecretBackend gLibsecretBackend;
#endif // Q_OS_LINUX

// ---------------------------------------------------------------------------
// 历史格式：纯 SM4（密钥写死在二进制里，等同明文）。
//
// 只读，不参与写入：新的落盘必须走平台后端。旧数据仍然读得出来，用户下次
// 保存时自动升级。
// ---------------------------------------------------------------------------
class LegacySm4Backend : public SecretBackend
{
public:
    QString id() const override { return QStringLiteral("sm4-legacy"); }
    QString prefix() const override { return QString(); }

    QStringList readablePrefixes() const override { return QStringList{QString()}; }

    bool isAvailable(QString *reason = nullptr) const override
    {
        Q_UNUSED(reason)
        return true;
    }

    bool writable() const override { return false; }

    bool protect(QString *out, const QString &key, const QString &plain, QString *error) const override
    {
        Q_UNUSED(out)
        Q_UNUSED(key)
        Q_UNUSED(plain)
        if (error) {
            *error = QStringLiteral("旧格式（内置密钥）只能读取，不能再写入");
        }
        return false;
    }

    bool unprotect(QString *plain, const QString &key, const QString &stored, QString *error) const override
    {
        Q_UNUSED(key)
        const QString value = sm4_decrypt_ecb(stored, SM4_KEY_SECRET);
        if (value.isEmpty()) {
            if (error) {
                *error = QStringLiteral("旧格式的凭据无法解密");
            }
            return false;
        }
        *plain = value;
        return true;
    }
};

const LegacySm4Backend gLegacySm4Backend;

// ---------------------------------------------------------------------------
// 别的平台写下来的格式：本机认得出格式，但没有对应后端。
//
// 不做成"解不开"的乱码，而是明确告诉用户"这条凭据由另一个平台的钥匙串保管"。
// ---------------------------------------------------------------------------
class ForeignBackend : public SecretBackend
{
public:
    ForeignBackend(QString id, QString prefix, QString reason)
        : m_id(std::move(id))
        , m_prefix(std::move(prefix))
        , m_reason(std::move(reason))
    {
    }

    QString id() const override { return m_id; }
    QString prefix() const override { return m_prefix; }
    QStringList readablePrefixes() const override { return QStringList{m_prefix}; }

    bool isAvailable(QString *reason = nullptr) const override
    {
        if (reason) {
            *reason = m_reason;
        }
        return false;
    }

    bool protect(QString *out, const QString &key, const QString &plain, QString *error) const override
    {
        Q_UNUSED(out)
        Q_UNUSED(key)
        Q_UNUSED(plain)
        if (error) {
            *error = m_reason;
        }
        return false;
    }

    bool unprotect(QString *plain, const QString &key, const QString &stored, QString *error) const override
    {
        Q_UNUSED(plain)
        Q_UNUSED(key)
        Q_UNUSED(stored)
        if (error) {
            *error = m_reason;
        }
        return false;
    }

private:
    QString m_id;
    QString m_prefix;
    QString m_reason;
};

// 平台缺失时的占位后端：延迟到首次查询时构造，避免 QString 在静态初始化阶段抛异常。
// Windows 上真正的 DPAPI 后端已编译进来，这个占位函数没有调用点，直接不编它以保持零告警。
#ifndef Q_OS_WIN
const ForeignBackend &foreignDpapi()
{
    static const ForeignBackend backend(
        QStringLiteral("dpapi"), QStringLiteral("dpapi:v2:"),
        QStringLiteral("这条凭据由 Windows DPAPI 保管，本机没有对应的保管后端"));
    return backend;
}
#endif

const ForeignBackend &foreignKeychain()
{
    static const ForeignBackend backend(
        QStringLiteral("keychain"), QStringLiteral("keychain:v1:"),
        QStringLiteral("这条凭据由 macOS 钥匙串保管，本机没有对应的保管后端"));
    return backend;
}

const ForeignBackend &foreignLibsecret()
{
    static const ForeignBackend backend(
        QStringLiteral("libsecret"), QStringLiteral("libsecret:v1:"),
        QStringLiteral("这条凭据由 Linux Secret Service 保管，本机没有对应的保管后端"));
    return backend;
}

} // namespace

const QList<const SecretBackend *> &realKnownSecretBackends()
{
    static const QList<const SecretBackend *> backends = [] {
        QList<const SecretBackend *> list;
#ifdef Q_OS_WIN
        list.append(&gDpapiBackend);
#else
        list.append(&foreignDpapi());
#endif
#ifdef Q_OS_MACOS
        list.append(&gKeychainBackend);
#else
        list.append(&foreignKeychain());
#endif
#ifdef Q_OS_LINUX
        list.append(&gLibsecretBackend);
#else
        list.append(&foreignLibsecret());
#endif
        // 历史格式永远排在最后：它只读，不能用来写。
        list.append(&gLegacySm4Backend);
        return list;
    }();
    return backends;
}

// 测试注入缝：无系统钥匙串的 headless CI 上，让单测装一个内存假后端来验证
// 落盘格式/往返/并发等编排逻辑。生产代码绝不调用，默认为空时行为完全不变。
//
// override 列表在 setter 里一次性构建（单测 initTestCase 主线程调用），之后
// 只读——secretBackendFor / writableSecretBackend 会在并发 worker 线程里遍历它，
// 不能在遍历路径上 clear/append。
namespace {
const QList<const SecretBackend *> *g_backendsOverride = nullptr;
}

void setWritableBackendOverrideForTesting(const SecretBackend *backend)
{
    static QList<const SecretBackend *> withOverride;
    if (backend == nullptr) {
        g_backendsOverride = nullptr;
        return;
    }
    withOverride.clear();
    withOverride.append(backend);  // 排最前：writable 优先选它、前缀优先认它
    for (const SecretBackend *other : realKnownSecretBackends()) {
        if (other != backend) {
            withOverride.append(other);  // legacy 仍可读、foreign 仍能识别
        }
    }
    g_backendsOverride = &withOverride;
}

const QList<const SecretBackend *> &knownSecretBackends()
{
    return g_backendsOverride != nullptr ? *g_backendsOverride : realKnownSecretBackends();
}

const SecretBackend *secretBackendFor(const QString &stored)
{
    // 先按非空前缀匹配：前缀是格式的显式标记，优先于"没有前缀"这个兜底。
    for (const SecretBackend *backend : knownSecretBackends()) {
        const auto &prefixes = backend->readablePrefixes();
        for (const QString &readable : prefixes) {
            if (!readable.isEmpty() && stored.startsWith(readable)) {
                return backend;
            }
        }
    }
    // 都没有匹配上：按历史的无前缀格式处理。
    for (const SecretBackend *backend : knownSecretBackends()) {
        const auto &prefixes = backend->readablePrefixes();
        for (const QString &readable : prefixes) {
            if (readable.isEmpty()) {
                return backend;
            }
        }
    }
    return nullptr;
}

const SecretBackend *writableSecretBackend()
{
    for (const SecretBackend *backend : knownSecretBackends()) {
        if (!backend->writable()) {
            continue;
        }
        if (!backend->isAvailable(nullptr)) {
            continue;
        }
        return backend;
    }
    return nullptr;
}

} // namespace app
