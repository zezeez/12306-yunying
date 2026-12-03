#ifndef APP_SECRET_STORE_H
#define APP_SECRET_STORE_H

#include <QString>

namespace app {

// 本地秘密（12306 密码、邮箱授权码）的落盘编解码。
//
// 历史做法是把 `SM4_KEY_SECRET` 硬编码进二进制、用 SM4-ECB「加密」后写进 QSettings：
// 密钥随安装包分发给所有用户，等价于明文（docs/ARCHITECTURE.md 已承认这一点），
// 拿到配置文件的任何进程/备份都能解出密码。
//
// 这里在 SM4 之上再套一层**平台凭据保护**（Windows 用 DPAPI，绑定当前登录用户），
// 落盘格式带前缀以便平滑迁移：
//
//   "dpapi:v1:" + base64(DPAPI(SM4(明文)))   —— 新写入的格式
//   "..."（无前缀）                            —— 旧格式（纯 SM4），仍可读
//
// 读取旧格式时照常解出明文，下次保存自动升级成新格式；平台不支持时退化为 SM4，
// 保证功能可用（安全性等同旧版，不倒退）。
class SecretStore
{
public:
    // 把明文编码成可落盘的字符串。空串返回空串。
    static QString protect(const QString &plain);

    // 还原明文。无法解密（换用户/换机器/数据损坏）时返回空串，调用方按"没有保存过"处理。
    static QString unprotect(const QString &stored);

    // 该字符串是否是平台保护过的格式（用于判断是否需要重新保存升级）。
    static bool isPlatformProtected(const QString &stored);

    // 把实现装进 core::setSecretCodec()，让 core 的配置装载能解出明文。
    // 必须在任何 ConfigData::loadFromStore() 之前调用（main() 一开始就调）。
    static void install();
};

} // namespace app

#endif // APP_SECRET_STORE_H
