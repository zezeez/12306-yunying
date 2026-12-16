#ifndef CORE_LOGIN_LOGIN_FLOW_H
#define CORE_LOGIN_LOGIN_FLOW_H

#include <QString>
#include <QVariantMap>

#include "core/protocol/request_params.h"

namespace core::loginflow {

// 本地登录回包在 JS 里的分支：status 是外层开关，真正的登录结论在 data 里。
// 这里只陈述事实，UI 文案与流程推进由 net/app 决定。
struct LocalLoginReply
{
    bool accepted = false;       // 外层 status
    bool loginOk = false;        // data.loginCheck == "Y"
    bool uamRequired = false;    // data.uamflag == "1"，需要切到统一认证
    bool refreshCaptcha = false; // 失败且没有明确提示：刷新验证码重试
    QString notice;              // data.message 或 messages[0]
    QString otherMessage;        // data.otherMsg，成功但要先提示
};

LocalLoginReply parseLocalLoginReply(const QVariantMap &reply);

// 本地登录：密码与 JS 一样用 SM4-ECB 加 '@' 前缀后再做表单编码。
void fillLocalLoginParams(RequestParams &params, const QString &userName,
                          const QString &plainPassword);

// 统一认证登录：/passport/web/login 的密码与 JS 一致——'@' + SM4-ECB(明文) 再整体
// 表单编码，并补齐 sessionId/sig/if_check_slide_passcode_token/scene/checkMode/randCode
// 空字段（N26 修复前发的是明文，且缺这些字段）。
void fillUamLoginParams(RequestParams &params, const QString &userName,
                        const QString &plainPassword);

// 短信验证：UAM 与本地两条链路的公共参数，密码编码一致（'@'+SM4-ECB）。
void fillSmsLoginParams(RequestParams &params, const QString &userName,
                        const QString &plainPassword, const QString &smsCode);

// /otn/login/userLogin：JS 用 POST 表单提交，表单体只有一个 _json_att。
void fillWebLoginParams(RequestParams &params);

// 与 12306 页面一致的凭据格式校验：用户名/邮箱/手机号 + 密码至少 6 位。
bool isValidUserName(const QString &value);
bool isValidPassword(const QString &value);

}  // namespace core::loginflow

#endif // CORE_LOGIN_LOGIN_FLOW_H
