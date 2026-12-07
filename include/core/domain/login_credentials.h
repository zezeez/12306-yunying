#ifndef CORE_DOMAIN_LOGIN_CREDENTIALS_H
#define CORE_DOMAIN_LOGIN_CREDENTIALS_H

#include <QString>

namespace core {

// 登录凭据 DTO：视图只负责把两个输入框原样交给这里，规则归 core。
//
// 用户名的首尾空格是输入习惯，可以裁掉；密码的首尾空格是**合法字符**，
// 裁掉后登录会失败，而且被裁过的错误值还会写进配置。两者必须分开处理。
struct LoginCredentials
{
    QString userName;
    QString password;   // 原样保存，任何情况下都不做 trimmed()

    static LoginCredentials fromRawInput(const QString &userNameInput,
                                         const QString &passwordInput);

    bool isValid() const;
};

} // namespace core

#endif // CORE_DOMAIN_LOGIN_CREDENTIALS_H
