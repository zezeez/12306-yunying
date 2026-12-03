#include "core/config/data_paths.h"
#include "net/pay/payclient.h"
#include "core/orderflow/orderflow.h"
#include "net/transport/httptransport.h"
#include "net/transport/tempfileregistry.h"
#include "core/domain/literals.h"
#include "core/config/appconfig.h"
#include "net/common/endpoints.h"
#include "lib/base64/include/base64.h"
#include "core/protocol/request_params.h"

#include <QDebug>
#include <QDomDocument>
#include <QNetworkReply>
#include <QTemporaryFile>
#include "net/transport/httptransport.h"

using net::http::HttpRequest;

using namespace core::orderflow;

PayClient::PayClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                     net::TempFileRegistry &tempFiles)
    : IPayService()
    , net::ProtocolClient(http, metrics, log)
    , m_tempFiles(tempFiles)
{
}

void PayClient::setSubmitToken(const QString &token)
{
    m_submitToken = token;
}


void PayClient::getMyPublicIp()
{
    QUrl url(_("https://ifconfig.me/ip"));
    QList<std::pair<QString, QString>> headers;

    headers.append(std::pair<QString, QString>(_("upgrade-insecure-"), _("1")));
    http().send(HttpRequest::anonymousGet(url, headers), [this](QNetworkReply *reply_) { getMyPublicIpReply(reply_); });
}

void PayClient::getMyPublicIpReply(QNetworkReply *reply)
{
    // ifconfig.me 返回的是 text/plain，不是 JSON：不能走 replyIsOk()
    // （它会把非 JSON 响应当成错误，又把 body 塞进 varMap["data"]），
    // 否则网络失败时会把上一次取到的公网 IP 覆盖成空串。
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "get public ip failed:" << reply->errorString();
        return;
    }
    const QString ip = QString::fromUtf8(reply->readAll()).trimmed();
    if (ip.isEmpty()) {
        qWarning() << "get public ip failed: empty body";
        return;
    }
    publicIp = ip;
    qDebug() << "public ip: " << publicIp;
}

void PayClient::queryNoCompleteOrder()
{
    QUrl url(_(QUERYNOCOMPLETEORDER));
    ReqParam param;

    param.put(_("_json_att"), QLatin1String(""));

    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { queryNoCompleteOrderReply(reply_); });
    logMessage(_("正在查询待支付订单..."));
}

void PayClient::queryNoCompleteOrderReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        handlePayError();
        return;
    }
    QVariantMap data = varMap[_("data")].toMap();
    QVariantList dbList = data[_("orderDBList")].toList();
    if (!dbList.isEmpty()) {
        QVariantMap itemMap = dbList[0].toMap();
        QString sequenceNo = itemMap[_("sequence_no")].toString();
        QVariantList ticketsList = itemMap[_("tickets")].toList();
        QString arriveTime;
        QVariantMap stationTrainMap;
        for (int i = 0; i < ticketsList.size(); i++) {
            stationTrainMap = ticketsList[i].toMap()[_("stationTrainDTO")].toMap();
            arriveTime += stationTrainMap[_("station_train_code")].toString() + ',' +
                   stationTrainMap[_("arrive_time")].toString() + ';';
        }
        payNoCompleteOrder(sequenceNo, arriveTime);
    } else {
        logMessage(_("当前没有待支付的订单"));
    }
}

void PayClient::payNoCompleteOrder(const QString &sequenceNo, const QString &arriveTime)
{
    QUrl url(_(PAYNOCOMPLETEORDER));
    ReqParam param;

    qDebug() << "sequence no: " << sequenceNo << " arrive time: " << arriveTime;
    param.put(_("sequence_no"), sequenceNo);
    param.put(_("pay_flag"), _("pay"));
    param.put(_("arrive_time_str"), core::Encoded(arriveTime.toUtf8().toPercentEncoding()));

    const AppConfig::ConfigSnapshot configData = AppConfig::instance().snapshot();
    if (!configData->paySetting.activePay) {
        logMessage(_("当前没有开启主动唤起支付，请先在'设置->支付设置'中开启主动唤起支付并选择支付方式"));
        handlePayError();
        return;
    }
    logMessage(_("正在支付订单号为%1的订单...").arg(sequenceNo));
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { payNoCompleteOrderReply(reply_); });
}

void PayClient::payNoCompleteOrderReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        handlePayError();
        return;
    }

    bool status = varMap[_("status")].toBool();
    if (!status) {
        qDebug() << "status is false";
        handlePayError();
        return;
    }
    QVariantMap data = varMap[_("data")].toMap();
    QString existError = data[_("existError")].toString();
    if (existError == _("Y")) {
        QString errorMsg = data[_("errorMsg")].toString();
        logMessage(_("尝试支付时遇到错误：") + errorMsg);
        handlePayError();
        return;
    }
    payOrderInit();
}

void PayClient::payOrderInit()
{
    QUrl url(_(PAYORDERINIT));
    ReqParam param;

    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), m_submitToken);

    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { payOrderInitReply(reply_); });
}

void PayClient::payOrderInitReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        // 支付初始化失败就不要再往下走：继续调用会让后续步骤拿到空 token，
        // 表现为“支付静默失败”。
        logMessage(_("支付初始化失败，已停止本次支付流程。"));
        handlePayError();
        return;
    }
    getMyPublicIp();
    payCheckNew();
}

void PayClient::payCheckNew()
{
    QUrl url(_(PAYCHECKNEW));
    ReqParam param;

    param.put(_("batch_nos"), QLatin1String(""));
    param.put(_("coach_nos"), QLatin1String(""));
    param.put(_("seat_nos"), QLatin1String(""));
    param.put(_("passenger_id_types"), QLatin1String(""));
    param.put(_("passenger_id_nos"), QLatin1String(""));
    param.put(_("passenger_names"), QLatin1String(""));
    param.put(_("allEncStr"), QLatin1String(""));
    param.put(_("insure_price_all"), QLatin1String(""));
    param.put(_("insure_types"), QLatin1String(""));
    param.put(_("if_buy_insure_only"), _("N"));
    param.put(_("ins_selected_time"), QLatin1String(""));
    param.put(_("ins_clause_time"), QLatin1String(""));
    param.put(_("ins_notice_time"), QLatin1String(""));
    param.put(_("hasBoughtIns"), QLatin1String(""));
    param.put(_("ins_id"), QLatin1String(""));
    param.put(_("_json_att"), QLatin1String(""));

    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { payCheckNewReply(reply_); });
    logMessage(_("正在主动唤起支付..."));
}

void PayClient::payCheckNewReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        handlePayError();
        return;
    }
    //qDebug() << varMap;
    QVariantMap data = varMap[_("data")].toMap();
    payForm = data[_("payForm")].toMap();

    payWebBusiness();
}

void PayClient::payGateway()
{
    //QUrl url(_(PAYGATEWAY));
    ReqParam param;

    QString epayUrl = payForm[_("epayurl")].toString();
    if (epayUrl.isEmpty()) {
        qDebug() << "epay url is empty";
        logMessage(_("无法找到支付地址, 支付中止"));
        handlePayError();
        return;
    }
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("interfaceName"), core::Encoded(payForm[_("interfaceName")].toByteArray().toPercentEncoding()));
    param.put(_("interfaceVersion"), core::Encoded(payForm[_("interfaceVersion")].toByteArray().toPercentEncoding()));
    param.put(_("tranData"), core::Encoded(payForm[_("tranData")].toByteArray().toPercentEncoding()));
    param.put(_("merSignMsg"), core::Encoded(payForm[_("merSignMsg")].toByteArray().toPercentEncoding()));
    param.put(_("appId"), payForm[_("appId")].toString());
    param.put(_("transType"), payForm[_("transType")].toString());

    qDebug() << __FUNCTION__ << _("请求参数：") << param.keys();

    http().send(HttpRequest::anonymousPost(QUrl(epayUrl), param), [this](QNetworkReply *reply_) { payGatewayReply(reply_); });
}

void PayClient::payGatewayReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        logMessage(_("支付网关返回异常，已停止本次支付流程。"));
        handlePayError();
        return;
    }

    payWebBusiness();
}

void PayClient::payWebBusiness()
{
    QUrl url(_(PAYWEBBUSINESS));
    ReqParam param;

    QString tranData = payForm[_("tranData")].toString();
    tranData.remove("\r\n");
    size_t len;
    char *data = (char *)decode_base64(tranData.toStdString().c_str(), tranData.size(), &len);
    data[len] = 0;
    QByteArray byteData(data);
    byteData.replace("GBK", "UTF-8");
    byteData.replace('\n', "");
    delete [] data;

    logMessage(_("正在打开支付页面..."));
    QDomDocument doc("tranData");
    if (!doc.setContent(byteData)) {
        logMessage(_("无法解析服务器返回的数据, 支付中止"));
        handlePayError();
        return;
    }
    QDomElement docElem = doc.documentElement();
    if (docElem.isNull()) {
        logMessage(_("支付表单为空, 支付中止"));
        handlePayError();
        return;
    }
    QDomNodeList nodeList = docElem.elementsByTagName(_("orderTimeoutDate"));
    if (nodeList.isEmpty()) {
        logMessage(_("无法找到支付截止时间, 支付中止"));
        handlePayError();
        return;
    }
    QDomElement e = nodeList.item(0).toElement();
    qDebug() << "orderTimeoutDate: " << e.text();

    // 对应PayMethodE
    QStringList bankId = {
        _("33000010"),  // 支付宝
        _("33000020"),  // 微信支付
        _("00011000"),  // 中国银联
        _("01020000"),  // 工商银行
        _("01030000"),  // 农业银行
        _("01040000"),  // 中国银行
        _("01050000"),  // 建设银行
        _("03080000"),  // 招商银行
        _("01009999"),  // 邮储银行
        _("03010000"),  // 交通银行
        _("00011001"),  // 中铁银通卡
        _("00000000")  // VISA国际卡
    };
    const AppConfig::ConfigSnapshot configData = AppConfig::instance().snapshot();
    int payMethod = configData->paySetting.payMethod < bankId.size() ? configData->paySetting.payMethod : 0;

    param.put(_("tranData"), core::Encoded(payForm[_("tranData")].toByteArray().toPercentEncoding()));
    param.put(_("transType"), payForm[_("transType")].toString());
    param.put(_("channelId"), _("1"));
    param.put(_("appId"), payForm[_("appId")].toString());
    param.put(_("merSignMsg"), core::Encoded(payForm[_("merSignMsg")].toByteArray().toPercentEncoding()));
    param.put(_("merCustomIp"), core::Encoded(publicIp.toUtf8().toPercentEncoding()));
    param.put(_("orderTimeoutDate"), e.text());
    param.put(_("paymentType"), _("0"));
    param.put(_("bankId"), bankId[payMethod]);
    param.put(_("businessType"), _("1"));
    qDebug() << __FUNCTION__;

    http().send(HttpRequest::anonymousPost(url, param), [this](QNetworkReply *reply_) { payWebBusinessReply(reply_); });
    //qDebug() << param.get();
}

void PayClient::payWebBusinessReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        QByteArray b = varMap[_("Content-Type")].toByteArray();
        if (b.startsWith("text/html")) {
            QByteArray data = varMap[_("data")].toByteArray();
            if (data.isEmpty()) {
                logMessage(_("支付出错：服务器返回数据为空，请前往12306网站或12306手机APP完成支付"));
                handlePayError();
                return;
            }
            QString cachePath = getAppCachePath();

            QTemporaryFile *tempFile = new QTemporaryFile(cachePath + _("/XXXXXX.html"));
            if (tempFile->open()) {
                int ret = tempFile->write(data);
                tempFile->close();
                if (ret > 0) {
                    emit paymentPageOpenRequested(QUrl::fromLocalFile(tempFile->fileName()));
                } else {
                    logMessage(_("无法写入数据到文件，请前往12306网站或12306手机APP完成支付"));
                }

                m_tempFiles.add(tempFile, 1000);
            } else {
                logMessage(_("打开支付页面失败，请前往12306网站或12306手机APP完成支付"));
                delete tempFile;
            }
        }
        http().resetRefererUrl();
        return;
    }
    http().resetRefererUrl();
    //qDebug() << varMap;
}

void PayClient::handlePayError()
{
    http().resetRefererUrl();
}

void PayClient::cqueryQueue()
{
    ReqParam param;
    http().send(HttpRequest::post(QUrl(_(CQUERYQUEUE)), param), [this](QNetworkReply *reply_) { cqueryQueueReply(reply_); });
    logMessage(_("正在查询待支付候补订单..."));
}

void PayClient::cqueryQueueReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }

    QVariantMap data = varMap[_("data")].toMap();
    bool flag = data[_("flag")].toBool();
    if (!flag) {
        logMessage(_("当前没有待支付的候补订单"));
        return;
    }
    int status = data[_("status")].toInt();
    if (status != 1) {
        logMessage(_("当前没有待支付的候补订单"));
        return;
    }
    QVariantMap order = data[_("order")].toMap();
    QString reserveNo = order[_("reserve_no")].toString();
    if (reserveNo.isEmpty()) {
        logMessage(_("当前没有待支付的候补订单"));
        return;
    }
    logMessage(_("查询到待支付的候补订单: ") + reserveNo);
    cpayNoCompleteOrder(reserveNo);
}

void PayClient::cpayNoCompleteOrder(const QString &reserveNo)
{
    QUrl url(_(CPAYNOCOMPLETEORDER));
    ReqParam param;
    const AppConfig::ConfigSnapshot configData = AppConfig::instance().snapshot();
    if (!configData->paySetting.activePay) {
        logMessage(_("当前没有开启主动唤起支付，请先在'设置->支付设置'中开启主动唤起支付并选择支付方式"));
        return;
    }
    param.put(_("reserve_no"), reserveNo);
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { cpayNoCompleteOrderReply(reply_); });
}

void PayClient::cpayNoCompleteOrderReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }
    //qDebug() << varMap;
    bool status = varMap[_("status")].toBool();
    if (status) {
        QVariantMap data = varMap[_("data")].toMap();
        bool flag = data[_("flag")].toBool();
        if (flag) {
            getMyPublicIp();
            cpayOrderInit();
        } else {
            logMessage(_("候补订单支付失败: ") + data[_("msg")].toString());
        }
    } else {
        logMessage(_("候补订单支付失败，请手动支付"));
    }
}

void PayClient::cpayOrderInit()
{
    QUrl url(_(CPAYORDERINIT));
    ReqParam param;
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { cpayOrderInitReply(reply_); });
}

void PayClient::cpayOrderInitReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }
    //qDebug() << varMap;
    cpayCheck();
}

void PayClient::cpayCheck()
{
    QUrl url(_(CPAYCHECK));
    ReqParam param;
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { cpayCheckReply(reply_); });
    logMessage(_("正在主动唤起支付..."));
}

void PayClient::cpayCheckReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }
    //qDebug() << varMap;
    QVariantMap data = varMap[_("data")].toMap();
    payForm = data[_("payForm")].toMap();

    payWebBusiness();
}
