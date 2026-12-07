#ifndef CORE_UPDATE_ED25519_H
#define CORE_UPDATE_ED25519_H

#include <QByteArray>
#include <QString>

namespace core::update {

// Ed25519 签名验证（RFC 8032），只做验证，不提供签名能力。
//
// 项目使用的 Qt 安装没有 OpenSSL 开发头文件/库，因此这里内置一个
// 自包含的验证器：字段运算用 radix-2^51 的 5 个 limb，用 128 位整数做
// 乘法累加（GCC/Clang 用 __int128，MSVC x64 用 intrinsics 适配）；哈希用
// Qt 的 SHA-512。两种工具链都能编译，正确性由 RFC 8032 官方测试向量
// 分别覆盖（tst_ed25519）。
//
// 参数长度不对、点不在曲线上、标量非规范、签名不匹配，一律返回 false。
bool verifyEd25519(const QByteArray &message, const QByteArray &signature,
                   const QByteArray &publicKey);

// 客户端内置的更新清单签名公钥（32 字节原始 Ed25519 公钥）。
// 用 `openssl genpkey -algorithm ED25519` 生成密钥对，取公钥 DER 的末 32 字节
// 替换实现里的十六进制常量；私钥留在发布流程中，不进仓库。
QByteArray trustedUpdatePublicKey();

// 更新清单的规范签名消息。签名覆盖所有参与"要不要装"决策的字段：
//   version / downloadUrl / sha256 / platform
// changeLog 只用于展示，不参与决策，因此不进签名；字段含换行时返回空串，
// 调用方必须拒绝，避免换行造成字段边界歧义。
QByteArray manifestSigningMessage(const QString &version, const QString &downloadUrl,
                                  const QString &sha256, const QString &platform);

} // namespace core::update

#endif // CORE_UPDATE_ED25519_H
