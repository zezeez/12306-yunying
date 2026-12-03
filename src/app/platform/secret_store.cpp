#include "app/platform/secret_store.h"
#include "core/config/secret_codec.h"

#include <QByteArray>
#include <QDebug>

#include "core/domain/app_constants.h"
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

const char kPlatformPrefix[] = "dpapi:v1:";

#ifdef Q_OS_WIN
// DPAPI：以当前用户为作用域加密，别的用户/别的机器拿不到明文。
// CRYPTPROTECT_LOCAL_MACHINE 故意不加——那会让同机任意进程都能解。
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
#endif

} // namespace

QString SecretStore::protect(const QString &plain)
{
    if (plain.isEmpty()) {
        return QString();
    }
    const QString legacy = sm4_encrypt_ecb(plain, SM4_KEY_SECRET);
#ifdef Q_OS_WIN
    const QByteArray blob = dpapiProtect(legacy.toUtf8());
    if (!blob.isEmpty()) {
        return QString::fromLatin1(kPlatformPrefix) +
               QString::fromLatin1(blob.toBase64());
    }
    // 平台保护失败时退化为旧格式：宁可等同旧版安全性，也不要丢掉用户已保存的凭据。
    qWarning() << "secret_store: DPAPI protect failed, falling back to legacy encoding";
#endif
    return legacy;
}

QString SecretStore::unprotect(const QString &stored)
{
    if (stored.isEmpty()) {
        return QString();
    }
    const QString prefix = QString::fromLatin1(kPlatformPrefix);
    if (stored.startsWith(prefix)) {
#ifdef Q_OS_WIN
        const QByteArray blob = QByteArray::fromBase64(stored.mid(prefix.size()).toLatin1());
        const QByteArray legacy = dpapiUnprotect(blob);
        if (legacy.isEmpty()) {
            // 换用户/换机器/数据损坏都会走到这里；按"没有保存过"处理，不吐乱码。
            qWarning() << "secret_store: DPAPI unprotect failed, secret ignored";
            return QString();
        }
        return sm4_decrypt_ecb(QString::fromUtf8(legacy), SM4_KEY_SECRET);
#else
        return QString();
#endif
    }
    // 旧格式：纯 SM4。继续支持读取，下次保存会被 protect() 升级。
    return sm4_decrypt_ecb(stored, SM4_KEY_SECRET);
}

bool SecretStore::isPlatformProtected(const QString &stored)
{
    return stored.startsWith(QString::fromLatin1(kPlatformPrefix));
}

namespace
{

// core 只认接口，具体实现（DPAPI + SM4）留在 app 层，避免 core 反向依赖 app。
class SecretCodecAdapter : public core::SecretCodec
{
public:
    QString protect(const QString &plain) const override
    {
        return SecretStore::protect(plain);
    }

    QString unprotect(const QString &stored) const override
    {
        return SecretStore::unprotect(stored);
    }
};

} // namespace

void SecretStore::install()
{
    static SecretCodecAdapter adapter;
    core::setSecretCodec(&adapter);
}

} // namespace app
