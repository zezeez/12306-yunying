#ifndef NET_HTTP_REQUEST_H
#define NET_HTTP_REQUEST_H

#include "core/protocol/request_params.h"
#include "net/common/useragent.h"
#include "net/common/querytype.h"

#include <QByteArray>
#include <QList>
#include <QUrl>
#include <QtNetwork/QNetworkRequest>

#include <utility>

namespace net::http {

using Header = std::pair<QString, QString>;
using Headers = QList<Header>;

enum class Method { Get, Post };
// Page: 走页面基准生成 Origin/Referer（普通请求与余票查询）；
// None: 裸匿名请求，不带 Origin/Referer/Cookie（公网 IP、升级包、支付网关）。
enum class RefererMode { Page, None };
// 是否把这次响应计入 RTT 样本。公网 IP 这类探测不进样本。
enum class RttMode { Sample, Skip };

// 重定向次数记在请求属性里，避免服务端互相指导致死循环。
constexpr QNetworkRequest::Attribute kRedirectCountAttr =
    static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1);
constexpr int kMaxRedirects = 5;

// 只描述"怎么重放"，不持有重放动作。默认封顶 5 次。
struct RedirectPolicy {
    int maxRedirects = kMaxRedirects;
    QUERYTYPE queryType = EQUERYDEFAULT;
    int redirectCount = 0;
};

// 一次请求的完整描述。传输层只有 send(const HttpRequest&, Handler) 一个入口：
// 新增请求形态只需在这里加一个工厂（或直接填字段），不用再给传输层加重载。
struct HttpRequest {
    Method method = Method::Get;
    QUrl url;
    Headers headers;
    QByteArray body;
    RedirectPolicy redirectPolicy;
    bool anonymous = false;
    RefererMode referer = RefererMode::Page;
    RttMode rtt = RttMode::Sample;

    // 可选：把响应体直接落盘到这个路径（下载更新包用）。
    //
    // 留空表示照旧把响应体交给业务 handler。填了之后传输层负责流式写盘与
    // 大小上限：内存占用与文件大小无关，也不用为了"拿到内容"把整个包
    // readAll 进内存再跨线程传一次同样大小的字节。
    //
    // 只有 200 的响应体会被写进文件：重定向提示、错误页都不是更新包。
    QString downloadToPath;
    // 落盘的大小上限（字节）。<= 0 表示不限。
    qint64 downloadMaxBytes = 0;

    // 普通请求：带页面 Referer 与 Cookie。
    static HttpRequest get(const QUrl &url, QUERYTYPE type = EQUERYDEFAULT)
    {
        HttpRequest r;
        r.url = url;
        r.redirectPolicy.queryType = type;
        return r;
    }
    static HttpRequest get(const QUrl &url, Headers headers, QUERYTYPE type = EQUERYDEFAULT)
    {
        HttpRequest r = get(url, type);
        r.headers = std::move(headers);
        return r;
    }
    static HttpRequest post(const QUrl &url, const core::RequestParams &params,
                            Headers headers = {})
    {
        HttpRequest r;
        r.method = Method::Post;
        r.url = url;
        r.body = params.toUtf8();
        r.headers = std::move(headers);
        return r;
    }

    // 余票查询：带页面 Referer，但不带 Cookie（原 get2）。
    static HttpRequest query(const QUrl &url, Headers headers = {})
    {
        HttpRequest r;
        r.url = url;
        r.anonymous = true;
        r.headers = std::move(headers);
        return r;
    }

    // 裸匿名请求：无 Origin/Referer/Cookie，自带 UA 与表单 Content-Type（原 anyGet）。
    static HttpRequest anonymousGet(const QUrl &url)
    {
        HttpRequest r;
        r.url = url;
        r.anonymous = true;
        r.referer = RefererMode::None;
        r.rtt = RttMode::Skip;
        r.headers = {{QStringLiteral("upgrade-insecure-"), QStringLiteral("1")},
                     {QStringLiteral("Content-Type"), QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8")},
                     {QStringLiteral("User-Agent"), QStringLiteral(USERAGENT)}};
        return r;
    }
    static HttpRequest anonymousGet(const QUrl &url, const Headers &headers)
    {
        HttpRequest r;
        r.url = url;
        r.anonymous = true;
        r.referer = RefererMode::None;
        r.rtt = RttMode::Skip;
        r.headers.append({QStringLiteral("Content-Type"), QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8")});
        r.headers.append(headers);
        r.headers.append({QStringLiteral("User-Agent"), QStringLiteral(USERAGENT)});
        return r;
    }
    // 原 anyPost：匿名但计入 RTT。
    static HttpRequest anonymousPost(const QUrl &url, const core::RequestParams &params)
    {
        HttpRequest r;
        r.method = Method::Post;
        r.url = url;
        r.body = params.toUtf8();
        r.anonymous = true;
        r.referer = RefererMode::None;
        r.headers = {{QStringLiteral("Content-Type"), QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8")},
                     {QStringLiteral("User-Agent"), QStringLiteral(USERAGENT)}};
        return r;
    }
};

} // namespace net::http

#endif // NET_HTTP_REQUEST_H
