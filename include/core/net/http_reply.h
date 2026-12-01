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
};

// 判定所需的事实，从 QNetworkReply 上取，不持有 reply 本身。
struct ReplyFacts {
    int networkError = 0;  // QNetworkReply::NetworkError 的整数值
    int httpStatus = 0;
    QByteArray contentType;
    bool hasRedirectTarget = false;
};

// 是不是"重试有意义"的传输错误。12306 侧主要关心 DNS 与超时；
// 4xx/5xx 由协议层按业务处理，不在这里重试。
bool isRetryableTransportError(int networkError);

bool isRedirectStatus(int httpStatus);

// Content-Type 是否属于 JSON（容忍 "application/json; charset=utf-8"、
// "application/vnd.api+json" 这类写法，大小写不敏感）。
bool isJsonContentType(const QByteArray &contentType);

// 把 3xx 的 Location 解析成绝对地址：相对路径按当前请求地址补全。
QUrl resolveRedirectUrl(const QUrl &requestUrl, const QString &location);

// 综合判定。`facts.hasRedirectTarget` 为假时，3xx 视为 RedirectLimit
// （服务端让跳转却没给目标，跟随下去没有意义）。
ReplyKind classifyReply(const ReplyFacts &facts);

// 给日志用的稳定短名，避免各处自己拼字符串。
const char *replyKindName(ReplyKind kind);

} // namespace core

#endif // CORE_NET_HTTP_REPLY_H
