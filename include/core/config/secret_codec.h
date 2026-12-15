#ifndef CORE_DATA_SECRET_CODEC_H
#define CORE_DATA_SECRET_CODEC_H

#include <QString>

namespace core
{

/**
 * @brief 秘密（密码、授权码）落盘编解码的注入点。
 *
 * core 负责"配置文件里存的不该是明文"，但具体怎么保护是平台问题（Windows DPAPI、
 * macOS Keychain、Linux libsecret），属于 app 层。让 core 直接调用 app::SecretStore 会
 * 把依赖方向反过来（check_layers.py 也会失败），所以这里只定义接口，app 在启动时
 * 装进来。
 *
 * 三条约定：
 *   1. 按键编解码：不同配置键是不同条目。平台钥匙串（Keychain / Secret Service）
 *      按条目存，合并成一个条目就没法单独更新某一个秘密。
 *   2. 失败必须能说出原因：Result.error 由实现给出措辞（实现在 app 层，可以写
 *      中文），core 只负责转发与拒绝落盘。
 *   3. 没有可用后端就不落盘：protect 失败时 ConfigStore 拒绝写这个键，绝不退化
 *      成一把写死在二进制里的密钥——那种"加密"等同明文。
 *
 * 只有持久化层（ConfigStore）可以调用这里的编解码函数。调用方一律通过
 * ConfigStore::value() 读秘密键——它返回的永远是模型明文。这里刻意不再暴露
 * 独立的 unprotectSecret()，避免"某些调用点自己解密、某些忘了"的三种表示。
 */
class SecretCodec
{
public:
    virtual ~SecretCodec() = default;

    // 编解码结果。ok=false 时 value 无意义，error 说明原因。
    struct Result {
        QString value;
        bool ok = true;
        QString error;
    };

    // 明文 → 落盘串。失败时 ok=false（调用方必须拒绝落盘）。
    virtual Result protect(const QString &key, const QString &plain) const = 0;

    // 落盘串 → 明文。失败时 ok=false（换机器/换用户/数据损坏都会走到这里）。
    virtual Result unprotect(const QString &key, const QString &stored) const = 0;

    // 从系统凭据后端彻底删除该键（R2-L8/F22）。默认 no-op 成功：
    // 自包含密文后端（DPAPI/旧 SM4）没有独立条目，假实现也不必覆盖。
    // 有外部条目的后端（Keychain/libsecret）必须覆盖它真正删除。
    virtual bool remove(const QString &key) const
    {
        (void)key;
        return true;
    }
};

/// 安装实现（传 nullptr 卸载）。不接管所有权，实现方必须保证生命周期覆盖进程。
void setSecretCodec(const SecretCodec *codec);
const SecretCodec *secretCodec();

// 由 ConfigStore::setValue() 在写秘密键时调用。
//
// 没有装实现时返回 ok=false：core 单独可用（单测）时装一个假实现即可，
// 但绝不会在没有保护的情况下把明文写进配置文件。
inline SecretCodec::Result protectSecret(const QString &key, const QString &plain)
{
    const SecretCodec *codec = secretCodec();
    if (!codec) {
        return SecretCodec::Result{QString(), false,
                                   QStringLiteral("no secret codec installed")};
    }
    return codec->protect(key, plain);
}

// 由 ConfigStore::value() 在读取秘密键时调用。
// 没有装实现时原样返回（core 单独可用）；失败时 ok=false、value 为空，
// 调用方必须显式报错，并且不得用默认值覆盖磁盘上的原密文。
inline SecretCodec::Result decodeSecret(const QString &key, const QString &stored)
{
    const SecretCodec *codec = secretCodec();
    if (!codec) {
        return SecretCodec::Result{stored, true, QString()};
    }
    return codec->unprotect(key, stored);
}

} // namespace core

#endif // CORE_DATA_SECRET_CODEC_H
