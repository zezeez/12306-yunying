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
 */
class SecretCodec
{
public:
    virtual ~SecretCodec() = default;
    virtual QString protect(const QString &plain) const = 0;
    virtual QString unprotect(const QString &stored) const = 0;
};

/// 安装实现（传 nullptr 卸载）。不接管所有权，实现方必须保证生命周期覆盖进程。
void setSecretCodec(const SecretCodec *codec);
const SecretCodec *secretCodec();

inline QString protectSecret(const QString &plain)
{
    const SecretCodec *codec = secretCodec();
    return codec ? codec->protect(plain) : plain;
}

inline QString unprotectSecret(const QString &stored)
{
    const SecretCodec *codec = secretCodec();
    return codec ? codec->unprotect(stored) : stored;
}

} // namespace core

#endif // CORE_DATA_SECRET_CODEC_H
