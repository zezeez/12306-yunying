#ifndef NET_HTTPTRANSPORT_H
#define NET_HTTPTRANSPORT_H

#include <QMap>
#include <QUrl>
#include <QList>
#include <QVector>
#include <functional>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkReply>
#include "core/net/request_params.h"
#include "net/networkadapter.h"
#include "net/querytype.h"

class NetHelper;
class QTimer;

// 传输层：发请求、跟重定向、量 RTT。不含任何业务语义，域类通过 owner.http() 使用它。
class HttpTransport
{
public:
    typedef std::function<void(QNetworkReply *)> ReplyHandler;
    using ReqParam = core::RequestParams;

    explicit HttpTransport(NetHelper &owner);
    ~HttpTransport();

    void setHeader(const QUrl &url, QNetworkRequest &request);
    void setHeader2(const QUrl &url, QNetworkRequest &request);
    void post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb);
    void post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers);
    void anyPost(const QUrl &url, ReqParam &param, const ReplyHandler &rcb);
    void get(const QUrl &url, const ReplyHandler &rcb);
    void get(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType);
    void get(const QUrl &url, const ReplyHandler &rcb, enum QUERYTYPE queryType);
    void get2(const QUrl &url, const ReplyHandler &rcb);
    void get2(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers);
    QNetworkReply *anyGet(const QUrl &url, const ReplyHandler &rcb);
    QNetworkReply *anyGet(const QUrl &url, const ReplyHandler &rcb,
                          QList<std::pair<QString, QString>> &headers);

    void getWithHandler(const QUrl &url, const NetworkAdapter::ReplyHandler &handler,
                        QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType,
                        int redirectCount = 0);
    void resetRefererUrl();
    void ignoreReply(QNetworkReply *reply);
    int caculateRTTDelay(QNetworkReply *reply, enum QNetworkReply::NetworkError errorNo);
    int checkReplyOk(QNetworkReply *reply);
    int replyIsOk(QNetworkReply *reply, QVariantMap &varMap);

private:
    NetHelper &owner;
    NetworkAdapter networkAdapter;
    QMap<QNetworkReply *, qint64> rttMap;
    QVector<int> rttSamples;
    QUrl refererUrl;
    QTimer *rttDelayTimer = nullptr;
};

#endif // NET_HTTPTRANSPORT_H
