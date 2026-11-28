#include "net/networkadapter.h"

#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>

#include "net/cookieapi.h"
#include <12306.h>

NetworkAdapter::NetworkAdapter()
    : primaryManager(new QNetworkAccessManager(this)),
      secondaryManager(new QNetworkAccessManager(this))
{
    primaryManager->setCookieJar(new CookieAPI);
    secondaryManager->setCookieJar(new QNetworkCookieJar);
    connect(primaryManager, &QNetworkAccessManager::finished,
            this, &NetworkAdapter::finish);
    connect(secondaryManager, &QNetworkAccessManager::finished,
            this, &NetworkAdapter::finish);
}

void NetworkAdapter::setHeaders(QNetworkRequest &request, const QUrl &url,
                                const QUrl &referer, bool useSecondaryCookieJar) const
{
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    request.setRawHeader("Origin", (referer.scheme() + QStringLiteral("://") +
                                    referer.host()).toLatin1());
    request.setRawHeader("Referer", referer.url().toLatin1());

    const QNetworkCookieJar *cookieJar = useSecondaryCookieJar ?
                                             secondaryManager->cookieJar() :
                                             primaryManager->cookieJar();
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

QNetworkReply *NetworkAdapter::get(const QNetworkRequest &request,
                                   const ReplyHandler &handler, bool useSecondary)
{
    QNetworkAccessManager *manager = useSecondary ? secondaryManager : primaryManager;
    return track(manager->get(request), handler);
}

QNetworkReply *NetworkAdapter::post(const QNetworkRequest &request,
                                    const QByteArray &body, const ReplyHandler &handler)
{
    return track(primaryManager->post(request, body), handler);
}

NetworkAdapter::ReplyHandler NetworkAdapter::handlerFor(QNetworkReply *reply) const
{
    return handlers.value(reply);
}

void NetworkAdapter::clearSecondaryConnectionCache()
{
    secondaryManager->clearConnectionCache();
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
    if (handler) {
        handler(reply);
    }
    handlers.remove(reply);
    reply->deleteLater();
}
