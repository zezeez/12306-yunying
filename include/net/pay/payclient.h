#ifndef NET_PAYCLIENT_H
#define NET_PAYCLIENT_H

#include "net/contracts/ipayservice.h"
#include "net/common/protocolclient.h"
#include <QObject>
#include <QString>
#include <QVariantMap>

class QNetworkReply;

namespace net { class TempFileRegistry; }

// 支付域：未完成订单查询与续付、支付页初始化、支付网关/网页收银台、
// 以及候补（cxxx）对应的排队与支付检查。纯协议层，不碰 UI。
class PayClient : public IPayService, public net::ProtocolClient
{
    Q_OBJECT
public:
    PayClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
              net::TempFileRegistry &tempFiles);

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

    // IPayService：由订单流在拿到 initDc 令牌后显式注入。
    void setSubmitToken(const QString &token) override;

private:
    net::TempFileRegistry &m_tempFiles;
    // 本轮下单的服务端令牌副本。只在支付域内使用，不再读 SessionData 大对象。
    QString m_submitToken;

    // 支付页表单与市网 IP：只在支付域内使用，随本类下沉。
    QString publicIp;
    QVariantMap payForm;

};

#endif // NET_PAYCLIENT_H
