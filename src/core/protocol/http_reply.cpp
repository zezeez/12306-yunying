#include "core/protocol/http_reply.h"

#include <QStringList>

namespace core {

bool isRetryableTransportError(int networkError)
{
    switch (networkError) {
    case networkErrorCode(NetworkErrorCode::RemoteHostClosed):
    case networkErrorCode(NetworkErrorCode::HostNotFound):
    case networkErrorCode(NetworkErrorCode::Timeout):
    case networkErrorCode(NetworkErrorCode::TemporaryNetworkFailure):
    case networkErrorCode(NetworkErrorCode::NetworkSessionFailed):
    case networkErrorCode(NetworkErrorCode::Unknown):
        return true;
    case networkErrorCode(NetworkErrorCode::ConnectionRefused):
    case networkErrorCode(NetworkErrorCode::SslHandshakeFailed):
    default:
        return false;
    }
}

bool isHttpStatusErrorCode(int networkError)
{
    // Qt 把 4xx/5xx 映射到 201..499 段（content 201-299 / protocol 301-399 /
    // server 401-499）的错误码。这类错误码表示"服务器回了包，只是状态码
    // 不成功"，不是网络故障，因此要按 HTTP 状态码分类而不是当成传输错误。
    return networkError >= 201 && networkError <= 499;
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
    {
        return QUrl();
    }

    QUrl url(trimmed);
    if (url.isRelative())
    {
        url = requestUrl.resolved(url);
    }
    return url;
}

bool isAllowedRedirectTarget(const QUrl &url)
{
    if (!url.isValid() || url.scheme() != QLatin1String("https")) {
        return false;
    }
    // 白名单用精确主机，不用后缀匹配：evil-12306.cn 之类不能蒙混过关。
    static const QStringList allowedHosts{
        QStringLiteral("kyfw.12306.cn"),
        QStringLiteral("epay.12306.cn"),
        QStringLiteral("www.12306.cn"),
        QStringLiteral("12306.cn"),
    };
    return allowedHosts.contains(url.host(), Qt::CaseInsensitive);
}

ReplyKind classifyReply(const ReplyFacts &facts)
{
    // 传输错误优先，但 4xx/5xx 是例外：Qt 把它们映射成 201..499 段的错误码，
    // 那表示"服务器回了包、只是状态码不成功"，要按状态码分类而不是当成断网。
    // 不做这个区分，404 会被报成"网络异常，请检查网络连接"，误导用户。
    const bool statusError = facts.httpStatus >= 400
                             && isHttpStatusErrorCode(facts.networkError);
    if (facts.networkError != 0 && !statusError) {
        return ReplyKind::TransportError;
    }

    if (isRedirectStatus(facts.httpStatus)) {
        // 没有跳转目标：跟下去没有意义。
        if (!facts.hasRedirectTarget) {
            return ReplyKind::RedirectLimit;
        }
        // 超过跟随上限：同样放弃（重放方也按这个上限判断）。
        if (facts.maxRedirects > 0 && facts.redirectCount >= facts.maxRedirects) {
            return ReplyKind::RedirectLimit;
        }
        return ReplyKind::Redirect;
    }

    if (facts.httpStatus < 200 || facts.httpStatus >= 300) {
        return ReplyKind::HttpStatusError;
    }

    return ReplyKind::Ok;
}

ReplyKind classifyContentType(const QByteArray &contentType)
{
    return isJsonContentType(contentType) ? ReplyKind::Ok : ReplyKind::NotJson;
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
