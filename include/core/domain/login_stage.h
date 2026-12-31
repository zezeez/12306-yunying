#ifndef CORE_DOMAIN_LOGIN_STAGE_H
#define CORE_DOMAIN_LOGIN_STAGE_H

#include <QMetaType>

namespace core {

// 登录流程当前所处的阶段。
//
// 失效场景：net 层用四个 "show/hide XxxRequested" 信号直接指挥界面切换控件：
// 网络线程在替界面决定长什么样。新版只陈述"现在是哪个阶段"，
// 具体怎么呈现由界面决定（ARCHITECTURE.md 的「网络不发 UI 命令」规则）。
//
// 注意这里只描述**输入凭据的种类**，不描述界面有几个页签：
// 界面自己决定短信验证是弹窗、还是切换输入区。
enum class LoginStage {
    UserNamePassword,  // 账号 + 密码
    SmsVerification,   // 短信验证码
};

} // namespace core

Q_DECLARE_METATYPE(core::LoginStage)

#endif // CORE_DOMAIN_LOGIN_STAGE_H
