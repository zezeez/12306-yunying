#include "core/domain/login_credentials.h"

#include "core/login/login_flow.h"

namespace core {

LoginCredentials LoginCredentials::fromRawInput(const QString &userNameInput,
                                                const QString &passwordInput)
{
    LoginCredentials result;
    result.userName = userNameInput.trimmed();
    // 密码保留原样：首尾空格可能是用户真实密码的一部分。
    result.password = passwordInput;
    return result;
}

bool LoginCredentials::isValid() const
{
    return loginflow::isValidUserName(userName) && loginflow::isValidPassword(password);
}

} // namespace core
