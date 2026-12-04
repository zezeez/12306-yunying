#include "net/transport/networkadapter.h"

#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>

#include "net/transport/cookieapi.h"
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

void NetworkAdapter::setHeaders(QNetworkRequest &request, const QUrl &url,
                                const QUrl &referer, bool anonymous) const
{
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    request.setRawHeader("Origin", (referer.scheme() + QStringLiteral("://") +
                                    referer.host()).toLatin1());
    request.setRawHeader("Referer", referer.url().toLatin1());

    if (anonymous) {
        return;
    }
    const QNetworkCookieJar *cookieJar = manager->cookieJar();
    const QList<QNetworkCookie> cookies = cookieJar->cookiesForUrl(url);
    QByteArray cookieHeader;
    for (const QNetworkCookie &cookie : cookies) {
        cookieHeader.append(cookie.toRawForm(QNetworkCookie::NameAndValueOnly));
        cookieHeader.append("; ");
    }
    if (cookieHeader.size() > 2) {
        cookieHeader.chop(2);
        request.setRawHeader("Cookie", cookieHeader);
    }
}

QNetworkRequest NetworkAdapter::applyAnonymity(const QNetworkRequest &request,
                                               bool anonymous) const
{
    if (!anonymous) {
        return request;
    }
    // 仅"不拼手动 Cookie 头"还不够：QNAM 默认 CookieLoadControlAttribute=Automatic，
    // 会照常从共享 CookieJar 取 Cookie 补到请求上，于是 get2/anyGet/anyPost 名义匿名、
    // 实则带上了登录会话。显式切到 Manual 才是真正的匿名开关；CookieJar 本身仍是
    // 一套，Set-Cookie 照常接收，会话状态不按传输方法分裂。
    QNetworkRequest adjusted = request;
    adjusted.setAttribute(QNetworkRequest::CookieLoadControlAttribute,
                          QNetworkRequest::Manual);
    return adjusted;
}

QNetworkReply *NetworkAdapter::get(const QNetworkRequest &request,
                                   const ReplyHandler &handler, bool anonymous)
{
    return track(manager->get(applyAnonymity(request, anonymous)), handler);
}

QNetworkReply *NetworkAdapter::post(const QNetworkRequest &request,
                                    const QByteArray &body, const ReplyHandler &handler,
                                    bool anonymous)
{
    return track(manager->post(applyAnonymity(request, anonymous), body), handler);
}

void NetworkAdapter::clearConnectionCache()
{
    manager->clearConnectionCache();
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
