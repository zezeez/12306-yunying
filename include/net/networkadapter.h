#ifndef NET_NETWORKADAPTER_H
#define NET_NETWORKADAPTER_H

#include <QByteArray>
#include <QMap>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QUrl>
#include <functional>

class QNetworkAccessManager;
class QNetworkCookieJar;

class NetworkAdapter : public QObject
{
    Q_OBJECT
public:
    typedef std::function<void(QNetworkReply *)> ReplyHandler;

    NetworkAdapter();

    void setHeaders(QNetworkRequest &request, const QUrl &url,
                    const QUrl &referer, bool useSecondaryCookieJar = false) const;
    QNetworkReply *get(const QNetworkRequest &request, const ReplyHandler &handler,
                       bool useSecondary = false);
    QNetworkReply *post(const QNetworkRequest &request, const QByteArray &body,
                        const ReplyHandler &handler);
    ReplyHandler handlerFor(QNetworkReply *reply) const;
    void clearSecondaryConnectionCache();

private:
    QNetworkReply *track(QNetworkReply *reply, const ReplyHandler &handler);
    void finish(QNetworkReply *reply);

    QNetworkAccessManager *primaryManager;
    QNetworkAccessManager *secondaryManager;
    QMap<QNetworkReply *, ReplyHandler> handlers;
};

#endif // NET_NETWORKADAPTER_H
