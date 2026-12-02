#ifndef CORE_DATA_SECRET_CODEC_H
#define CORE_DATA_SECRET_CODEC_H

#include <QString>

namespace core
{

/**
 * @brief 秘密（密码、授权码）落盘编解码的注入点。
 *
 * core 负责"配置文件里存的不该是明文"，但具体怎么保护是平台问题（Windows DPAPI、
 * macOS Keychain、libsecret），属于 app 层。让 core 直接调用 app::SecretStore 会
 * 把依赖方向反过来（check_layers.py 也会失败），所以这里只定义接口，app 在启动时
 * 装进来；没有装实现时就退化为原样存取，保证 core 单独可用、测试不需要平台支持。
 *
 * 只有持久化层（ConfigStore）可以调用这里的解码函数。调用方一律通过
 * ConfigStore::value() 读秘密键——它返回的永远是模型明文。这里刻意不再暴露
 * 独立的 unprotectSecret()，避免"某些调用点自己解密、某些忘了"的三种表示。
 */
class SecretCodec
{
public:
    virtual ~SecretCodec() = default;
    virtual QString protect(const QString &plain) const = 0;
    virtual QString unprotect(const QString &stored) const = 0;

    // 带显式错误报告的解码。默认实现基于 unprotect：空输入视为"本来就没存"
    // （成功解出空明文），非空输入却解出空串视为失败——换机器/数据损坏/坏 base64
    // 都会走到这里。平台实现可覆盖以给出更精确的判断。
    struct DecodeResult {
        QString value;
        bool ok = true;
    };
    virtual DecodeResult decode(const QString &stored) const
    {
        const QString plain = unprotect(stored);
        if (!stored.isEmpty() && plain.isEmpty()) {
            return DecodeResult{QString(), false};
        }
        return DecodeResult{plain, true};
    }
};

/// 安装实现（传 nullptr 卸载）。不接管所有权，实现方必须保证生命周期覆盖进程。
void setSecretCodec(const SecretCodec *codec);
const SecretCodec *secretCodec();

inline QString protectSecret(const QString &plain)
{
    const SecretCodec *codec = secretCodec();
    return codec ? codec->protect(plain) : plain;
}

// 由 ConfigStore::value() 在读取秘密键时调用。没有装实现时原样返回（core 单独可用），
// 非空输入即视为成功；失败时 ok=false、value 为空，调用方必须显式报错并回落默认值。
inline SecretCodec::DecodeResult decodeSecret(const QString &stored)
{
    const SecretCodec *codec = secretCodec();
    if (!codec) {
        return SecretCodec::DecodeResult{stored, true};
    }
    return codec->decode(stored);
}

} // namespace core

#endif // CORE_DATA_SECRET_CODEC_H
