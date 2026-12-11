#ifndef CORE_NET_HTTP_REPLY_H
#define CORE_NET_HTTP_REPLY_H

#include <QByteArray>
#include <QString>
#include <QUrl>

namespace core {

// 一次 HTTP 响应在"传输层"视角下的结论。
//
// 传输层原来只有一个 `int` 返回值（0 / -1），于是 -1 同时代表网络错误、HTTP
// 状态错误、非 JSON 响应、JSON 解析失败和"重定向已接管"，调用方无法区分
// "可重试的瞬时错误" 与 "业务拒绝" 与 "本次响应不算数，等下一次"。这些判定
// 都是纯函数，放在 core 里以便单测（netlib 本身不参与单元测试）。
enum class ReplyKind {
    Ok,               // 2xx + JSON：可以交给协议层解析
    TransportError,   // QNetworkReply 级错误（DNS/超时/断连）
    Redirect,         // 3xx：传输层已按原方法重放，本次响应不应被解析
    RedirectLimit,    // 3xx 但超过跟随上限，或服务端没给 Location
    HttpStatusError,  // 非 2xx/非 3xx
    NotJson,          // 2xx 但 Content-Type 不是 JSON（多为 HTML 错误页）
    MalformedJson,    // 2xx + JSON Content-Type，但内容解析失败
    BusinessError,    // HTTP/JSON 都正常，但业务字段明确拒绝（由业务层标记）
};

// 判定所需的事实，从 QNetworkReply 上取，不持有 reply 本身。
//
// 这里只放**传输层**事实：网络错误码、HTTP 状态码、重定向。
// 响应体是不是 JSON 不在这里判定 —— 那属于解析阶段，用
// isJsonContentType() 单独判（ReplyClassifier::parseJson 负责）。
struct ReplyFacts {
    int networkError = 0;  // QNetworkReply::NetworkError 的整数值
    int httpStatus = 0;
    // 3xx 的 Location 解析后是否得到一个可用目标。
    bool hasRedirectTarget = false;
    // 已经跟随过的重定向次数与上限（上限 0 表示不限）。
    int redirectCount = 0;
    int maxRedirects = 0;
};

// QNetworkReply::NetworkError 的数值在 core 层以命名常量镜像：
// corelib 不能依赖 QtNetwork（层门禁禁止 core 链接网络模块），net 层的用例负责
// 校验这些数值与 Qt 枚举一致。ConnectionRefusedError=1 明确**不可重试**——
// 用户关了代理/端口错时重试只会放大故障，旧实现把它误标成 UnknownNetworkError。
enum class NetworkErrorCode : int {
    ConnectionRefused = 1,
    RemoteHostClosed = 2,
    HostNotFound = 3,
    Timeout = 4,
    OperationCanceled = 5,
    SslHandshakeFailed = 6,
    TemporaryNetworkFailure = 7,
    NetworkSessionFailed = 8,
    Unknown = 99,
};

constexpr int networkErrorCode(NetworkErrorCode code)
{
    return static_cast<int>(code);
}

// 是不是"重试有意义"的传输错误。12306 侧主要关心 DNS、超时、断连与会话失败；
// ConnectionRefused / SSL 失败属于明确错误，不重试。
bool isRetryableTransportError(int networkError);

// Qt 把 4xx/5xx 映射成 content/server 段错误码（201..499）：
// 这类回包**不是**网络故障，它带着 HTTP 状态码，要按状态码分类。
// 判定时与 httpStatus >= 400 一起看，只有两者同时成立才算状态错误。
bool isHttpStatusErrorCode(int networkError);

bool isRedirectStatus(int httpStatus);

// Content-Type 是否属于 JSON（容忍 "application/json; charset=utf-8"、
// "application/vnd.api+json" 这类写法，大小写不敏感）。
bool isJsonContentType(const QByteArray &contentType);

// 把 3xx 的 Location 解析成绝对地址：相对路径按当前请求地址补全。
// 返回值未通过 isAllowedRedirectTarget() 前不得重放（见下）。
QUrl resolveRedirectUrl(const QUrl &requestUrl, const QString &location);

// 重定向目标必须 https 且主机在 12306 白名单内。跨主机跳转会丢弃 POST body
// 与自定义头，避免把证件号/手机号送到任意主机或明文 http。
bool isAllowedRedirectTarget(const QUrl &url);

// 综合判定。`facts.hasRedirectTarget` 为假时，3xx 视为 RedirectLimit
// （服务端让跳转却没给目标，跟随下去没有意义）。
//
// 这是**传输层**判定：回答"响应有没有正常到达、是不是 3xx、状态码是否可接受"。
// 响应体是不是 JSON 由 classifyContentType() 在解析阶段单独判。
ReplyKind classifyReply(const ReplyFacts &facts);

// 解析阶段的第一次判定：响应体是不是 JSON。
// 分成两段是因为"响应到达"与"内容可解析"是两件事：
// 合并成一个判定会让 404 的 HTML 错误页被报成 NotJson，而不是 HttpStatusError。
ReplyKind classifyContentType(const QByteArray &contentType);

// 给日志用的稳定短名，避免各处自己拼字符串。
const char *replyKindName(ReplyKind kind);

// 一次检查的结论：kind 回答"发生了什么"，category 回答"该不该重试/是不是终态"。
// 传输层只填网络/HTTP/解析事实；业务层可用 withCategory() 覆盖成会话失效或业务拒绝，
// 不再让所有失败都挤在同一个 -1 里。Redirect 是"本次响应不算数"，既不是成功也不是失败。
enum class FailureCategory {
    None,             // Ok / Redirect
    Transient,        // 超时、DNS、429/5xx、服务端"系统忙"：重试有意义
    SessionExpired,   // isRelogin/login_flag=false：要重新登录，不是网络抖动
    BusinessRejected, // 无票、人证未通过、业务规则拒绝：本轮重试无意义
    Protocol,         // 非 JSON、JSON 损坏、重定向超限、缺字段
    Fatal             // 取消、证书错误、4xx（除 429）等明确不可重试的传输错误
};

struct ReplyResult {
    ReplyKind kind = ReplyKind::Ok;
    FailureCategory category = FailureCategory::None;
    int networkError = 0;
    int httpStatus = 0;
    // 给日志用的短说明；绝不写响应体、token、证件号。
    QString detail;

    bool isOk() const
    {
        return kind == ReplyKind::Ok && category == FailureCategory::None;
    }
    bool isRedirect() const { return kind == ReplyKind::Redirect; }
    bool isFailure() const { return !isOk() && !isRedirect(); }
    bool isRetryable() const { return category == FailureCategory::Transient; }

    // 业务层把"status=false"翻译成明确的类别，同时保留原始分类信息在 detail 里。
    ReplyResult withCategory(FailureCategory next, const QString &message) const
    {
        ReplyResult out = *this;
        out.category = next;
        if (!message.isEmpty()) {
            out.detail = message;
        }
        return out;
    }
};

// 5xx/429 是可重试的服务端状态；其它 4xx 与 501/505 不是。
bool isRetryableHttpStatus(int httpStatus);

// 由 kind + 网络错误码 + HTTP 状态码构造完整结论（含 category）。
ReplyResult makeReplyResult(ReplyKind kind, int networkError, int httpStatus,
                            const QString &detail = QString());

// 给日志/测试用的稳定短名。
const char *failureCategoryName(FailureCategory category);

} // namespace core

#endif // CORE_NET_HTTP_REPLY_H
