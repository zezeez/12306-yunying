#include "core/net/http_reply.h"

namespace core {

bool isRetryableTransportError(int networkError)
{
    // 与 QNetworkReply::NetworkError 对应：HostNotFoundError=3,
    // TimeoutError=4, UnknownNetworkError=1（断网时常落到 UnknownNetworkError）。
    return networkError == 3 || networkError == 4 || networkError == 1;
}

bool isRedirectStatus(int httpStatus)
{
    return httpStatus >= 300 && httpStatus < 400 && httpStatus != 304;
}

bool isJsonContentType(const QByteArray &contentType)
{
    const QByteArray lower = contentType.trimmed().toLower();
    // "application/json"、"application/json; charset=utf-8"、"text/json"、
    // "application/vnd.api+json" 都算；"text/html" 与空 Content-Type 不算。
    return lower.startsWith("application/json") || lower.startsWith("text/json")
           || lower.contains("+json");
}

QUrl resolveRedirectUrl(const QUrl &requestUrl, const QString &location)
{
    const QString trimmed = location.trimmed();
    if (trimmed.isEmpty())
        return QUrl();

    QUrl url(trimmed);
    if (url.isRelative())
        url = requestUrl.resolved(url);
    return url;
}

ReplyKind classifyReply(const ReplyFacts &facts)
{
    if (facts.networkError != 0)
        return ReplyKind::TransportError;

    if (isRedirectStatus(facts.httpStatus)) {
        if (!facts.hasRedirectTarget)
            return ReplyKind::RedirectLimit;
        return ReplyKind::Redirect;
    }

    if (facts.httpStatus < 200 || facts.httpStatus >= 300)
        return ReplyKind::HttpStatusError;

    if (!isJsonContentType(facts.contentType))
        return ReplyKind::NotJson;

    return ReplyKind::Ok;
}

const char *replyKindName(ReplyKind kind)
{
    switch (kind) {
    case ReplyKind::Ok:               return "ok";
    case ReplyKind::TransportError:   return "transport-error";
    case ReplyKind::Redirect:         return "redirect";
    case ReplyKind::RedirectLimit:    return "redirect-limit";
    case ReplyKind::HttpStatusError:  return "http-status-error";
    case ReplyKind::NotJson:          return "not-json";
    case ReplyKind::MalformedJson:    return "malformed-json";
    }
    return "unknown";
}

} // namespace core
