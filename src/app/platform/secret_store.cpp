#include "app/platform/secret_store.h"

#include "app/platform/secretbackend.h"
#include "core/config/config_keys.h"
#include "core/log/log_bus.h"

namespace app {

namespace {

// 秘密键的界面用名：日志里写"登录密码"比写"login/passwd"有用。
QString secretDisplayName(const QString &key)
{
    if (key == QLatin1String(core::kLoginPasswd)) {
        return QStringLiteral("登录密码");
    }
    if (key == QLatin1String(core::kEmailNotifyAuthCode)) {
        return QStringLiteral("邮箱授权码");
    }
    return key;
}

core::SecretCodec::Result failure(const QString &error)
{
    core::SecretCodec::Result result;
    result.ok = false;
    result.error = error;
    return result;
}

} // namespace

core::SecretCodec::Result SecretStore::protect(const QString &key, const QString &plain)
{
    if (plain.isEmpty()) {
        // 空明文就是"没有凭据"：不产生密文，也不需要后端。
        return core::SecretCodec::Result();
    }
    const SecretBackend *backend = writableSecretBackend();
    if (backend == nullptr) {
        return failure(QStringLiteral("本机没有可用的凭据保管后端（需要系统钥匙串或 DPAPI 支持）"));
    }
    QString stored;
    QString error;
    if (!backend->protect(&stored, key, plain, &error)) {
        return failure(error.isEmpty() ? QStringLiteral("凭据写入失败") : error);
    }
    return core::SecretCodec::Result{stored, true, QString()};
}

core::SecretCodec::Result SecretStore::unprotect(const QString &key, const QString &stored)
{
    if (stored.isEmpty()) {
        return core::SecretCodec::Result();
    }
    const SecretBackend *backend = secretBackendFor(stored);
    if (backend == nullptr) {
        return failure(QStringLiteral("无法识别这条凭据的存储格式"));
    }
    QString plain;
    QString error;
    if (!backend->unprotect(&plain, key, stored, &error)) {
        return failure(error.isEmpty() ? QStringLiteral("凭据解密失败") : error);
    }
    return core::SecretCodec::Result{plain, true, QString()};
}

QString SecretStore::backendName()
{
    const SecretBackend *backend = writableSecretBackend();
    return backend == nullptr ? QString() : backend->id();
}

namespace {

// core 只认接口，具体实现（平台后端）留在 app 层，避免 core 反向依赖 app。
class SecretCodecAdapter : public core::SecretCodec
{
public:
    void setLogBus(core::LogBus *bus) { m_logBus = bus; }

    Result protect(const QString &key, const QString &plain) const override
    {
        const Result result = SecretStore::protect(key, plain);
        if (!result.ok && m_logBus) {
            m_logBus->post(QStringLiteral("%1未保存：%2")
                               .arg(secretDisplayName(key), result.error));
        }
        return result;
    }

    Result unprotect(const QString &key, const QString &stored) const override
    {
        const Result result = SecretStore::unprotect(key, stored);
        if (!result.ok && m_logBus) {
            m_logBus->post(QStringLiteral("%1无法解密：%2")
                               .arg(secretDisplayName(key), result.error));
        }
        return result;
    }

private:
    core::LogBus *m_logBus = nullptr;
};

} // namespace

void SecretStore::install(core::LogBus *logBus)
{
    static SecretCodecAdapter adapter;
    adapter.setLogBus(logBus);
    core::setSecretCodec(&adapter);
}

} // namespace app
