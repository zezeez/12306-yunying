#ifndef CORE_DOMAIN_SMTP_DIRECTORY_H
#define CORE_DOMAIN_SMTP_DIRECTORY_H

#include <QString>

namespace core {

// 邮箱域名 → SMTP 服务器的映射。失效场景：这张表写在设置页视图里，既没法脱离
// 控件测试，也与界面选项耦合；现在它是 core 的纯函数，视图只做绑定。
//
// 约定：@yahoo.com 等已知域名走表内特例；未知域名按 smtp.<domain> 推断；
// 空域名返回空串（调用方据此拒绝写入，避免把空服务器写进配置）。
QString smtpServerForDomain(const QString &domain);

} // namespace core

#endif // CORE_DOMAIN_SMTP_DIRECTORY_H
