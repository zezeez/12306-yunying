#include "core/protocol/http_reply.h"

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
    case ReplyKind::BusinessError:    return "business-error";
    }
    return "unknown";
}

bool isRetryableHttpStatus(int httpStatus)
{
    return httpStatus == 429 || httpStatus == 500 || httpStatus == 502 ||
           httpStatus == 503 || httpStatus == 504;
}

ReplyResult makeReplyResult(ReplyKind kind, int networkError, int httpStatus,
                            const QString &detail)
{
    ReplyResult result;
    result.kind = kind;
    result.networkError = networkError;
    result.httpStatus = httpStatus;
    result.detail = detail;

    switch (kind) {
    case ReplyKind::Ok:
    case ReplyKind::Redirect:
        result.category = FailureCategory::None;
        break;
    case ReplyKind::TransportError:
        result.category = isRetryableTransportError(networkError)
                              ? FailureCategory::Transient
                              : FailureCategory::Fatal;
        break;
    case ReplyKind::HttpStatusError:
        result.category = isRetryableHttpStatus(httpStatus)
                              ? FailureCategory::Transient
                              : FailureCategory::Fatal;
        break;
    case ReplyKind::RedirectLimit:
    case ReplyKind::NotJson:
    case ReplyKind::MalformedJson:
        result.category = FailureCategory::Protocol;
        break;
    case ReplyKind::BusinessError:
        result.category = FailureCategory::BusinessRejected;
        break;
    }
    return result;
}

const char *failureCategoryName(FailureCategory category)
{
    switch (category) {
    case FailureCategory::None:             return "none";
    case FailureCategory::Transient:        return "transient";
    case FailureCategory::SessionExpired:   return "session-expired";
    case FailureCategory::BusinessRejected: return "business-rejected";
    case FailureCategory::Protocol:         return "protocol";
    case FailureCategory::Fatal:            return "fatal";
    }
    return "unknown";
}

} // namespace core
