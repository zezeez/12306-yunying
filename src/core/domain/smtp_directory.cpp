#include "core/domain/smtp_directory.h"

namespace core {
namespace {

struct SmtpRule
{
    const char *domain;
    const char *server;
};

// 常见邮箱的 SMTP 服务器。这里只放"域名 → 主机"这一条规则，
// 端口、SSL 开关由配置单独决定，不在本表里重复表达。
constexpr SmtpRule kSmtpRules[] = {
    {"@163.com", "smtp.163.com"},
    {"@126.com", "smtp.126.com"},
    {"@qq.com", "smtp.qq.com"},
    {"@outlook.com", "smtp.outlook.com"},
    {"@sina.com", "smtp.sina.com"},
    {"@gmail.com", "smtp.gmail.com"},
    {"@yahoo.com", "smtp.mail.yahoo.com"},
    {"@139.com", "smtp.139.com"},
    {"@189.cn", "smtp.189.cn"},
    {"@wo.cn", "smtp.wo.cn"},
    {"@88.com", "smtp.88.com"},
};

} // namespace

QString smtpServerForDomain(const QString &domain)
{
    const QString trimmed = domain.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }

    const QString key = trimmed.startsWith(QLatin1Char('@'))
                            ? trimmed
                            : QLatin1Char('@') + trimmed;
    for (const SmtpRule &rule : kSmtpRules) {
        if (key.compare(QLatin1String(rule.domain), Qt::CaseInsensitive) == 0) {
            return QLatin1String(rule.server);
        }
    }

    const QString suffix = trimmed.startsWith(QLatin1Char('@')) ? trimmed.mid(1) : trimmed;
    return suffix.isEmpty() ? QString() : QLatin1String("smtp.") + suffix;
}

} // namespace core
