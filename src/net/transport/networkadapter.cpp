#include "net/transport/networkadapter.h"

#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>

#include "net/transport/cookieapi.h"
#include "net/transport/http_request.h"
#include "net/common/endpoints.h"
#include "net/common/useragent.h"
#include "core/log/log_bus.h"

NetworkAdapter::NetworkAdapter(core::LogBus *log)
    : manager(new QNetworkAccessManager(this))
{
    // 只保留一套连接与 CookieJar：之前按 get2/anyGet 走次 Jar 的写法会让
    // 查询与下单落在两个会话里，重启后次 Jar 丢失，登录态难以解释。
    manager->setCookieJar(new CookieAPI(log));
    connect(manager, &QNetworkAccessManager::finished,
            this, &NetworkAdapter::finish);
}

namespace {

// 容器会话 Cookie 白名单：Session 作用域只放行这些，登录态（tk/uamtk/设备指纹）
// 一律不过滤出来。12306 的 queryE→queryG 链只要求 JSESSIONID 这类容器会话标识。
bool isSessionCookie(const QNetworkCookie &cookie)
{
    return cookie.name().compare("JSESSIONID", Qt::CaseInsensitive) == 0;
}

} // namespace

void NetworkAdapter::setHeaders(QNetworkRequest &request, const QUrl &url,
                                const QUrl &referer,
                                net::http::CookieScope cookies) const
{
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    request.setRawHeader("Origin", (referer.scheme() + QStringLiteral("://") +
                                    referer.host()).toLatin1());
    request.setRawHeader("Referer", referer.url().toLatin1());

    if (cookies == net::http::CookieScope::None) {
        return;
    }
    const QNetworkCookieJar *cookieJar = manager->cookieJar();
    const QList<QNetworkCookie> cookieList = cookieJar->cookiesForUrl(url);

    if (cookies == net::http::CookieScope::Session) {
        // 关键点：Session 的 JSESSIONID 必须来自匿名阶段的快照，不能用 Jar 里
        // 登录成功后换发的那个值——否则服务器仍能凭它关联登录会话，不算匿名。
        // 快照为空（尚未捕获/登录态下拒绝捕获）时退化为 Jar 里的值，避免丢
        // JSESSIONID 触发 error.html 重定向。
        QByteArray sessionId = anonymousSessionId();
        if (sessionId.isEmpty()) {
            for (const QNetworkCookie &cookie : cookieList) {
                if (isSessionCookie(cookie)) {
                    sessionId = cookie.value();
                    break;
                }
            }
        }
        if (!sessionId.isEmpty()) {
            request.setRawHeader("Cookie", "JSESSIONID=" + sessionId);
        }
        return;
    }

    QByteArray cookieHeader;
    for (const QNetworkCookie &cookie : cookieList) {
        cookieHeader.append(cookie.toRawForm(QNetworkCookie::NameAndValueOnly));
        cookieHeader.append("; ");
    }
    if (cookieHeader.size() > 2) {
        cookieHeader.chop(2);
        request.setRawHeader("Cookie", cookieHeader);
    }
}

QNetworkRequest NetworkAdapter::applyCookieScope(const QNetworkRequest &request,
                                                 net::http::CookieScope cookies) const
{
    if (cookies == net::http::CookieScope::Full) {
        return request;
    }
    // 仅"不拼手动 Cookie 头"还不够：QNAM 默认 CookieLoadControlAttribute=Automatic，
    // 会照常从共享 CookieJar 取 Cookie 补到请求上。Session/None 都必须显式切到
    // Manual——Session 靠上面手动拼的白名单放行 JSESSIONID，None 则一条都不带。
    // CookieJar 本身仍是一套，Set-Cookie 照常接收，会话状态不按传输方法分裂。
    QNetworkRequest adjusted = request;
    adjusted.setAttribute(QNetworkRequest::CookieLoadControlAttribute,
                          QNetworkRequest::Manual);
    return adjusted;
}

QNetworkReply *NetworkAdapter::get(const QNetworkRequest &request,
                                   const ReplyHandler &handler,
                                   net::http::CookieScope cookies)
{
    return track(manager->get(applyCookieScope(request, cookies)), handler);
}

QNetworkReply *NetworkAdapter::post(const QNetworkRequest &request,
                                    const QByteArray &body, const ReplyHandler &handler,
                                    net::http::CookieScope cookies)
{
    return track(manager->post(applyCookieScope(request, cookies), body), handler);
}

void NetworkAdapter::clearConnectionCache()
{
    manager->clearConnectionCache();
}

bool NetworkAdapter::captureAnonymousSession()
{
    auto *jar = qobject_cast<CookieAPI *>(manager->cookieJar());
    return jar ? jar->captureAnonymousSession() : false;
}

QByteArray NetworkAdapter::anonymousSessionId() const
{
    auto *jar = qobject_cast<const CookieAPI *>(manager->cookieJar());
    return jar ? jar->anonymousSessionId() : QByteArray();
}

void NetworkAdapter::clearAnonymousSession()
{
    if (auto *jar = qobject_cast<CookieAPI *>(manager->cookieJar())) {
        jar->clearAnonymousSession();
    }
}

QNetworkReply *NetworkAdapter::track(QNetworkReply *reply, const ReplyHandler &handler)
{
    Q_ASSERT_X(handler, "NetworkAdapter::track", "A reply handler is required");
    handlers.insert(reply, handler);
    return reply;
}

void NetworkAdapter::finish(QNetworkReply *reply)
{
    const ReplyHandler handler = handlers.value(reply);
    handlers.remove(reply);
    if (m_shuttingDown) {
        // 关停中：只清理，不回调协议对象（它们可能已经被销毁）。
        reply->deleteLater();
        return;
    }
    if (handler) {
        handler(reply);
    }
    reply->deleteLater();
}

void NetworkAdapter::abortAllReplies()
{
    m_shuttingDown = true;
    const QList<QNetworkReply *> replies = handlers.keys();
    for (QNetworkReply *reply : replies) {
        if (!reply) {
            continue;
        }
        reply->abort();
        reply->deleteLater();
    }
    handlers.clear();
}
