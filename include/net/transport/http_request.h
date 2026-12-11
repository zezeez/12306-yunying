#ifndef NET_HTTP_REQUEST_H
#define NET_HTTP_REQUEST_H

#include "core/protocol/request_params.h"
#include "net/common/useragent.h"
#include "net/common/querytype.h"
#include "net/transport/request_handle.h"

#include <QByteArray>
#include <QList>
#include <QUrl>
#include <QtNetwork/QNetworkRequest>

#include <utility>

namespace net::http {

using Header = std::pair<QString, QString>;
using Headers = QList<Header>;

enum class Method { Get, Post };
// 单 QNAM 下的请求级 Cookie 作用域。历史上用第二个 QNAM + 空 Jar 实现"匿名"，
// Jar 合并后隔离下沉到这里：manager 只有一套，按请求决定带哪些 Cookie。
//   Full:    带 CookieJar 里匹配该 URL 的全部 Cookie（普通请求、下单）。
//   Session: 只带容器会话 Cookie（JSESSIONID），过滤登录态——登录态下的匿名查询。
//   None:    完全不带 Cookie（公网 IP、升级包、支付网关）。
// 注意：余票查询绝不能用 None，那会丢 JSESSIONID 并被 302 到 error.html。
enum class CookieScope { Full, Session, None };
// Page: 走页面基准生成 Origin/Referer（普通请求与余票查询）；
// None: 裸匿名请求，不带 Origin/Referer/Cookie（公网 IP、升级包、支付网关）。
enum class RefererMode { Page, None };
// 是否把这次响应计入 RTT 样本。公网 IP 这类探测不进样本。
enum class RttMode { Sample, Skip };

// 重定向次数记在请求属性里，避免服务端互相指导致死循环。
constexpr QNetworkRequest::Attribute kRedirectCountAttr =
    static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1);
constexpr int kMaxRedirects = 5;

// 用户设置 → 查询 Cookie 作用域。只有 Full/Session 两种：匿名查询开关只过滤
// 登录态 Cookie，不会关掉 JSESSIONID，否则查询会被 302 到 error.html。
// R1-B5.3：Session 的 JSESSIONID 只能来自匿名快照；快照缺失时传输层失败关闭，
// 绝不回退到 Jar 里的登录值。快照由匿名引导请求（anonymousSessionBootstrap）
// 显式建立，它是查询侧唯一允许用 None 访问 LEFTTICKETINIT 的路径。
inline CookieScope queryCookieScope(bool anonymousQuery)
{
    return anonymousQuery ? CookieScope::Session : CookieScope::Full;
}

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
    CookieScope cookies = CookieScope::Full;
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

    // 本请求的空闲传输超时（毫秒）：这么长时间没有任何字节流动就中止。
    // 默认沿用普通接口的 10s；大文件下载等长间隔场景按请求覆盖。
    int transferTimeoutMs = 10000;

    // 可选的当前活动 reply 句柄：随重定向链按 shared_ptr 传递，每跳由
    // HttpTransport::send() 更新。需要"取消当前请求"的调用方（余票查询）用它
    // abort 到真正的活动 hop，而不是 send() 同步返回的首发 reply。
    RequestHandlePtr handle;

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

    // 余票查询：带页面 Referer，作用域由调用方按配置决定（原 get2）。
    //
    // 12306 的 leftTicket 查询链（queryE→queryG）要求带 JSESSIONID 这类会话
    // Cookie，否则会被 302 到 www.12306.cn/mormhweb/logFiles/error.html
    // （正文"网络可能存在问题，请您重试一下"），被误判成设备限流。JSESSIONID
    // 是容器会话标识，不是登录态：未登录时由 leftTicket/init、login/conf 下发。
    //
    // scope 只能是 Full 或 Session：
    //   Full    带全部 Cookie（含登录态），默认；
    //   Session 只带 JSESSIONID，实现"登录状态下的匿名查询"（用户设置项开启时）。
    // 绝不能传 None——丢掉 JSESSIONID 会直接回到 error.html。
    static HttpRequest query(const QUrl &url, Headers headers = {},
                             CookieScope scope = CookieScope::Full)
    {
        HttpRequest r;
        r.url = url;
        r.cookies = scope;
        r.headers = std::move(headers);
        return r;
    }

    // R1-B5.3：匿名会话引导。只在组合根确认「匿名查询已开启且快照为空」时发，
    // 目标是 LEFTTICKETINIT——该端点会下发新的匿名 JSESSIONID。
    // Cookie=None：必须零 Cookie，绝不能像 initLoginCookie 那样带出持久化登录态；
    // Referer=Page：该端点要求页面基准；RTT 不进样本（引导不是业务请求）。
    // 回包的 Set-Cookie 不走 Jar（Save=Manual），由调用方读原始响应头取快照。
    static HttpRequest anonymousSessionBootstrap(const QUrl &url)
    {
        HttpRequest r;
        r.url = url;
        r.cookies = CookieScope::None;
        r.referer = RefererMode::Page;
        r.rtt = RttMode::Skip;
        return r;
    }

    // 裸匿名请求：无 Origin/Referer/Cookie，自带 UA 与表单 Content-Type（原 anyGet）。
    static HttpRequest anonymousGet(const QUrl &url)
    {
        HttpRequest r;
        r.url = url;
        r.cookies = CookieScope::None;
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
        r.cookies = CookieScope::None;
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
        r.cookies = CookieScope::None;
        r.referer = RefererMode::None;
        r.headers = {{QStringLiteral("Content-Type"), QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8")},
                     {QStringLiteral("User-Agent"), QStringLiteral(USERAGENT)}};
        return r;
    }
};

} // namespace net::http

#endif // NET_HTTP_REQUEST_H
