#ifndef NET_PAYCLIENT_H
#define NET_PAYCLIENT_H

#include "net/ipayservice.h"
#include "net/protocolclient.h"
#include <QObject>
#include <QString>
#include <QVariantMap>

class QNetworkReply;
class SessionData;

namespace net { class TempFileRegistry; }

// 支付域：未完成订单查询与续付、支付页初始化、支付网关/网页收银台、
// 以及候补（cxxx）对应的排队与支付检查。纯协议层，不碰 UI。
class PayClient : public IPayService, public net::ProtocolClient
{
    Q_OBJECT
public:
    PayClient(HttpTransport &http, NetEvents &events, core::LogBus &log,
              SessionData &session, net::TempFileRegistry &tempFiles);

    void getMyPublicIp();
    void getMyPublicIpReply(QNetworkReply *reply);
    void queryNoCompleteOrder() override;
    void queryNoCompleteOrderReply(QNetworkReply *reply);
    void payNoCompleteOrder(const QString &sequenceNo, const QString &arriveTime);
    void payNoCompleteOrderReply(QNetworkReply *reply);
    void payOrderInit();
    void payOrderInitReply(QNetworkReply *reply);
    void payCheckNew();
    void payCheckNewReply(QNetworkReply *reply);
    void payGateway();
    void payGatewayReply(QNetworkReply *reply);
    void payWebBusiness();
    void payWebBusinessReply(QNetworkReply *reply);
    void handlePayError();
    void cqueryQueue() override;
    void cqueryQueueReply(QNetworkReply *reply);
    void cpayNoCompleteOrder(const QString &reserveNo);
    void cpayNoCompleteOrderReply(QNetworkReply *reply);
    void cpayOrderInit();
    void cpayOrderInitReply(QNetworkReply *reply);
    void cpayCheck();
    void cpayCheckReply(QNetworkReply *reply);

private:
    SessionData &m_session;
    net::TempFileRegistry &m_tempFiles;

    // 支付页表单与市网 IP：只在支付域内使用，随本类下沉。
    QString publicIp;
    QVariantMap payForm;

};

#endif // NET_PAYCLIENT_H
