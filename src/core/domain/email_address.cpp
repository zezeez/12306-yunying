#include "core/domain/email_address.h"

namespace core
{

EmailAddressParts splitEmailAddress(const QString &text)
{
    EmailAddressParts parts;
    const QString trimmed = text.trimmed();
    const int at = static_cast<int>(trimmed.indexOf('@'));
    if (at < 0) {
        parts.local = trimmed;
        return parts;
    }
    parts.local = trimmed.left(at);
    // 第二个 '@' 之后的内容是重复拼出来的域名，直接丢掉。
    const int secondAt = static_cast<int>(trimmed.indexOf('@', at + 1));
    parts.domain = (secondAt < 0) ? trimmed.mid(at) : trimmed.mid(at, secondAt - at);
    if (parts.domain == QLatin1String("@")) {
        parts.domain.clear();
    }
    return parts;
}

QString composeEmailAddress(const QString &local, const QString &domain)
{
    QString trimmedLocal = local.trimmed();
    const int at = static_cast<int>(trimmedLocal.indexOf('@'));
    if (at >= 0) {
        trimmedLocal = trimmedLocal.left(at);
    }

    QString trimmedDomain = domain.trimmed();
    if (!trimmedDomain.isEmpty() && trimmedDomain.at(0) != QLatin1Char('@')) {
        trimmedDomain.prepend(QLatin1Char('@'));
    }
    const int secondAt = static_cast<int>(trimmedDomain.indexOf(QLatin1Char('@'), 1));
    if (secondAt >= 0) {
        trimmedDomain = trimmedDomain.left(secondAt);
    }
    if (trimmedDomain == QLatin1String("@")) {
        trimmedDomain.clear();
    }

    return trimmedLocal + trimmedDomain;
}

QString normalizeEmailAddress(const QString &text)
{
    const EmailAddressParts parts = splitEmailAddress(text);
    return composeEmailAddress(parts.local, parts.domain);
}

} // namespace core
