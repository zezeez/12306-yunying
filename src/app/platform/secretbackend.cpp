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
// 仅 Linux 的 secret-tool 子进程路径用到；其它平台不编译这两个常量以保持零告警。
#ifdef Q_OS_LINUX
constexpr int kStartTimeoutMs = 5000;
constexpr int kFinishTimeoutMs = 15000;
#endif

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
//
// R2-P0-02：改用原生 Security.framework 的 SecItem API。此前用 security CLI
// 的 `add-generic-password -w`（不带值）从 stdin 读密码，真实行为是交互式
// 两次提示，GUI 下保存凭据失败/超时；且退出码/英文错误字面量判定脆弱。
// 原生 API 参数化传入密码（不经 ps、不经 stdin）、按 OSStatus 精确判定，
// 且与 CLI 写入的条目同 service/account，可互相读取（向后兼容）。
//
// 仍保留 blocksOnExternalProcess()=true：SecItem 在钥匙串锁定时也可能弹出
// 授权提示，禁止在 GUI 线程同步执行，SecretStore 会把它挪到工作线程。
// ---------------------------------------------------------------------------
#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

// baseQuery()/CFDataCreate() 返回 nullptr 都是 CoreFoundation 分配失败，
// 用 SecBase.h 的 errSecAllocate（-108, memory allocation error）上报；
// Security.framework 里没有 errSecUnknown 这个常量。
class KeychainBackend : public SecretBackend
{
public:
    QString id() const override { return QStringLiteral("keychain"); }
    QString prefix() const override { return QStringLiteral("keychain:v1:"); }
    bool blocksOnExternalProcess() const override { return true; }

    // 原生 API 随系统库提供，本机始终可用；保留接口形状供统一协商。
    bool isAvailable(QString *reason = nullptr) const override
    {
        Q_UNUSED(reason)
        return true;
    }

    bool protect(QString *out, const QString &key, const QString &plain, QString *error) const override
    {
        CFMutableDictionaryRef query = baseQuery(key);
        if (query == nullptr) {
            setError(error, QStringLiteral("构造钥匙串查询失败"), errSecAllocate);
            return false;
        }
        // 对应 CLI 的 -U：先删旧条目。errSecItemNotFound 属正常（首次写入）。
        OSStatus status = SecItemDelete(query);
        if (status != errSecSuccess && status != errSecItemNotFound) {
            setError(error, QStringLiteral("覆盖钥匙串条目失败"), status);
            CFRelease(query);
            return false;
        }
        const QByteArray dataBytes = plain.toUtf8();
        CFDataRef data = CFDataCreate(nullptr,
                                      reinterpret_cast<const UInt8 *>(dataBytes.constData()),
                                      static_cast<CFIndex>(dataBytes.size()));
        if (data == nullptr) {
            setError(error, QStringLiteral("构造钥匙串数据失败"), errSecAllocate);
            CFRelease(query);
            return false;
        }
        CFDictionarySetValue(query, kSecValueData, data);
        CFRelease(data);
        status = SecItemAdd(query, nullptr);
        CFRelease(query);
        if (status != errSecSuccess) {
            setError(error, QStringLiteral("写入 macOS 钥匙串失败"), status);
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
        CFMutableDictionaryRef query = baseQuery(entry);
        if (query == nullptr) {
            setError(error, QStringLiteral("构造钥匙串查询失败"), errSecAllocate);
            return false;
        }
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
        CFTypeRef result = nullptr;
        const OSStatus status = SecItemCopyMatching(query, &result);
        CFRelease(query);
        if (status != errSecSuccess) {
            // errSecItemNotFound（换机器、换用户）与真实错误分开报告。
            if (status == errSecItemNotFound) {
                if (error) {
                    *error = QStringLiteral("macOS 钥匙串里没有这条凭据");
                }
            } else {
                setError(error, QStringLiteral("读取 macOS 钥匙串失败"), status);
            }
            return false;
        }
        if (result == nullptr) {
            if (error) {
                *error = QStringLiteral("macOS 钥匙串里没有这条凭据");
            }
            return false;
        }
        CFDataRef data = static_cast<CFDataRef>(result);
        const char *bytes = reinterpret_cast<const char *>(CFDataGetBytePtr(data));
        const CFIndex length = CFDataGetLength(data);
        QString value = (bytes != nullptr && length > 0)
            ? QString::fromUtf8(bytes, static_cast<int>(length))
            : QString();
        CFRelease(data);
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
        CFMutableDictionaryRef query = baseQuery(key);
        if (query == nullptr) {
            setError(error, QStringLiteral("构造钥匙串查询失败"), errSecAllocate);
            return false;
        }
        const OSStatus status = SecItemDelete(query);
        CFRelease(query);
        // R2-P1-15：只有 errSecItemNotFound 视为幂等成功，其余 OSStatus 上抛，
        // 不再依赖英文错误字面量（locale 变化会误判）。
        if (status != errSecSuccess && status != errSecItemNotFound) {
            setError(error, QStringLiteral("删除 macOS 钥匙串条目失败"), status);
            return false;
        }
        return true;
    }

private:
    // 构造含 class/account/service 的查询字典；调用方负责 CFRelease。
    static CFMutableDictionaryRef baseQuery(const QString &key)
    {
        const QByteArray accountBytes = key.toUtf8();
        CFStringRef account = CFStringCreateWithCString(
            nullptr, accountBytes.constData(), kCFStringEncodingUTF8);
        CFStringRef service = CFStringCreateWithCString(
            nullptr, kServiceName, kCFStringEncodingUTF8);
        CFMutableDictionaryRef query = CFDictionaryCreateMutable(
            nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const bool ok = (query != nullptr && account != nullptr && service != nullptr);
        if (ok) {
            CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
            CFDictionarySetValue(query, kSecAttrAccount, account);
            CFDictionarySetValue(query, kSecAttrService, service);
        }
        if (account != nullptr) {
            CFRelease(account);
        }
        if (service != nullptr) {
            CFRelease(service);
        }
        if (!ok) {
            // 任何一段构造失败都不能返回"空字典"，否则 SecItemAdd 会写到无
            // account/service 的条目上，污染钥匙串且永远读不回来。
            if (query != nullptr) {
                CFRelease(query);
            }
            return nullptr;
        }
        return query;
    }

    static void setError(QString *error, const QString &prefix, OSStatus status)
    {
        if (error != nullptr) {
            *error = prefix + QStringLiteral("（OSStatus %1）").arg(static_cast<int>(status));
        }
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

// macOS 上真正的钥匙串后端已编译进来，这个占位函数在 macOS 没有调用点，
// 只在 Windows / Linux 用作"本机没有该后端"的占位；非 macOS 才编，保持零告警。
#ifndef Q_OS_MACOS
const ForeignBackend &foreignKeychain()
{
    static const ForeignBackend backend(
        QStringLiteral("keychain"), QStringLiteral("keychain:v1:"),
        QStringLiteral("这条凭据由 macOS 钥匙串保管，本机没有对应的保管后端"));
    return backend;
}
#endif

// 同理：libsecret 占位只在非 Linux 平台有调用点。
#ifndef Q_OS_LINUX
const ForeignBackend &foreignLibsecret()
{
    static const ForeignBackend backend(
        QStringLiteral("libsecret"), QStringLiteral("libsecret:v1:"),
        QStringLiteral("这条凭据由 Linux Secret Service 保管，本机没有对应的保管后端"));
    return backend;
}
#endif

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
