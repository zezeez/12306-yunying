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
#include "net/protocolclient.h"
#include "net/networkadapter.h"
#include "net/querytype.h"

class QTimer;

// 传输层：发请求、跟重定向、量 RTT。不含任何业务语义，域类通过构造注入使用它。
class HttpTransport : public net::EventClient
{
public:
    typedef std::function<void(QNetworkReply *)> ReplyHandler;
    using ReqParam = core::RequestParams;

    HttpTransport(NetEvents &events, core::LogBus &log);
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
    // 关停：取消全部在途请求，此后 finished 不再回调协议层。
    void abortAll();
    void resetRefererUrl();
    void ignoreReply(QNetworkReply *reply);
    int caculateRTTDelay(QNetworkReply *reply, enum QNetworkReply::NetworkError errorNo);
    int checkReplyOk(QNetworkReply *reply);
    int replyIsOk(QNetworkReply *reply, QVariantMap &varMap);

private:
    // 重定向需要按原方法重放：把发起请求时的 method/body/头部记下来，
    // 否则 302 之后的 POST（登录、下单）会被降级成 GET 并丢掉 body。
    struct RedirectSource {
        bool isPost = false;
        QByteArray body;
        QList<std::pair<QString, QString>> headers;
        bool anonymous = false;   // 不带 Cookie 的匿名请求（含 anyGet/anyPost）
        QUERYTYPE queryType = EQUERYDEFAULT;
        int redirectCount = 0;
    };
    void rememberRequest(QNetworkReply *reply, const RedirectSource &source);
    void replayRedirect(QNetworkReply *reply, const QUrl &url, const RedirectSource &source);

    NetworkAdapter networkAdapter;
    QMap<QNetworkReply *, qint64> rttMap;
    QMap<QNetworkReply *, RedirectSource> redirectSources;
    QVector<int> rttSamples;
    QUrl refererUrl;
    QTimer *rttDelayTimer = nullptr;
};

// 兼容别名：协议层各实现直接用 ReqParam 构造表单参数，避免每处都写 HttpTransport::ReqParam。
using ReqParam = HttpTransport::ReqParam;

#endif // NET_HTTPTRANSPORT_H
