#include "nethelper.h"
#include "core/orderflow/impl/orderflowimpl.h"
#include "core/query/queryticket.h"
#include "app/data/appdata.h"
#include "12306.h"
#include <QDebug>
#include <QUrl>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>
#include <QTemporaryFile>

using namespace app;

#define REQUESTTIMEOUT 10000
#define _ QStringLiteral

NetHelper::NetHelper(QObject *parent) : QObject(parent),
    queryOrderTimer(nullptr),
    queryCandidateTimer(nullptr)
{
#ifdef HAS_CDN
    connect(&cdn, &Cdn::logMessage, this, &NetHelper::logMessage);
    connect(&cdn, &Cdn::availableCdnCountChanged,
            this, &NetHelper::cdnAvailabilityUpdated);
#endif

    queryLeftTicketUrl = _(QUERYTICKETBASEURL);

    netStatSample.fill(0, ENETHELPERSTATMAX);
    statSnapshot.resize(2);
    statSnapshot[0].fill(0, ENETHELPERSTATMAX);
    statSnapshot[1].fill(0, ENETHELPERSTATMAX);
    capSnapTimer = new QTimer;
    connect(capSnapTimer, &QTimer::timeout, this, [this] () {
        statSnapshot[1] = statSnapshot[0];
        statSnapshot[0] = netStatSample;
        QVector<int> v;
        for (int i = 0; i < statSnapshot[0].size(); i++) {
            v.append(statSnapshot[0][i] - statSnapshot[1][i]);
        }
        emit statisticsUpdated(v);
    });
    capSnapTimer->setInterval(60 * 60 * 1000);
    capSnapTimer->start();
    rttDelayTimer = new QTimer;
    connect(rttDelayTimer, &QTimer::timeout, this, [this] () {
        int total = 0;
        if (rttSamples.isEmpty()) {
            return;
        }
        for (auto &d : rttSamples) {
            total += d;
        }
        total /= rttSamples.size();
        emit delayUpdated(total);
        rttSamples.clear();
    });
    rttDelayTimer->setInterval(30 * 60 * 1000);
    rttDelayTimer->start();
    keepLoginTimer = new QTimer;
    connect(keepLoginTimer, &QTimer::timeout, this, &NetHelper::keepLogin);
    keepLoginTimer->setInterval(5 * 60 * 1000);
    refererUrl.setUrl(_("https://kyfw.12306.cn/otn/resources/login.html"));
    orderFlowImpl = new OrderFlowImpl(*this);
    queryTicketImpl = new QueryTicket(*this, sessionData_, AppConfig::instance().data());
}

void NetHelper::configureOrderMachines()
{
    orderFlowImpl->configureOrderMachines();
}

void NetHelper::setSelectedPassengerNames(const QStringList &names)
{
    orderFlowImpl->setSelectedPassengerNames(names);
}

void NetHelper::setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                             const QSet<QString> &selectedTrains)
{
    orderFlowImpl->setCandidateSelectionSnapshot(seatTypes, selectedTrains);
}

void NetHelper::setSeatSelectionSnapshot(QChar seatType, const QString &seats,
                                         int bedLow, int bedMiddle, int bedHigh)
{
    orderFlowImpl->setSeatSelectionSnapshot(seatType, seats, bedLow, bedMiddle, bedHigh);
}

bool NetHelper::advanceOrderFlow(app::OrderFlowState next)
{
    return orderFlowImpl->advanceOrderFlow(next);
}

bool NetHelper::advanceCandidateFlow(app::CandidateFlowState next)
{
    return orderFlowImpl->advanceCandidateFlow(next);
}

void NetHelper::applyOrderFlowResult(app::OrderFlowState next)
{
    orderFlowImpl->applyOrderFlowResult(next);
}

void NetHelper::applyCandidateFlowResult(app::CandidateFlowState next)
{
    orderFlowImpl->applyCandidateFlowResult(next);
}

bool NetHelper::isOrderFlow(app::OrderFlowState state) const
{
    return orderFlowImpl->isOrderFlow(state);
}

bool NetHelper::isCandidateFlow(app::CandidateFlowState state) const
{
    return orderFlowImpl->isCandidateFlow(state);
}

void NetHelper::stopTicketFlows()
{
    orderFlowImpl->stopTicketFlows();
}

void NetHelper::queryDiffDateTicket(const QString &date)
{
    orderFlowImpl->queryDiffDateTicket(date);
}

void NetHelper::queryDiffDateTicketReply(QNetworkReply *reply)
{
    orderFlowImpl->queryDiffDateTicketReply(reply);
}

app::CandidateFlowState NetHelper::processDiffDateTicketReply(QNetworkReply *reply)
{
    return orderFlowImpl->processDiffDateTicketReply(reply);
}

void NetHelper::checkUser()
{
    orderFlowImpl->checkUser();
}

app::OrderFlowState NetHelper::requestCheckUser()
{
    return orderFlowImpl->requestCheckUser();
}

void NetHelper::checkUserReply(QNetworkReply *reply)
{
    orderFlowImpl->checkUserReply(reply);
}

app::OrderFlowState NetHelper::processCheckUserReply(QNetworkReply *reply)
{
    return orderFlowImpl->processCheckUserReply(reply);
}

app::OrderFlowState NetHelper::initDc()
{
    return orderFlowImpl->initDc();
}

void NetHelper::initDcReply(QNetworkReply *reply)
{
    orderFlowImpl->initDcReply(reply);
}

app::OrderFlowState NetHelper::processInitDcReply(QNetworkReply *reply)
{
    return orderFlowImpl->processInitDcReply(reply);
}

void NetHelper::handleError()
{
    orderFlowImpl->handleError();
}

void NetHelper::cleanupOrderFailure()
{
    orderFlowImpl->cleanupOrderFailure();
}

app::OrderFlowState NetHelper::submitOrderRequest()
{
    return orderFlowImpl->submitOrderRequest();
}

void NetHelper::submitOrderRequestReply(QNetworkReply *reply)
{
    orderFlowImpl->submitOrderRequestReply(reply);
}

app::OrderFlowState NetHelper::processSubmitOrderRequestReply(QNetworkReply *reply)
{
    return orderFlowImpl->processSubmitOrderRequestReply(reply);
}

app::OrderFlowState NetHelper::checkOrderInfo()
{
    return orderFlowImpl->checkOrderInfo();
}

void NetHelper::checkOrderInfoReply(QNetworkReply *reply)
{
    orderFlowImpl->checkOrderInfoReply(reply);
}

app::OrderFlowState NetHelper::processCheckOrderInfoReply(QNetworkReply *reply)
{
    return orderFlowImpl->processCheckOrderInfoReply(reply);
}

app::OrderFlowState NetHelper::getQueueCount()
{
    return orderFlowImpl->getQueueCount();
}

void NetHelper::getQueueCountReply(QNetworkReply *reply)
{
    orderFlowImpl->getQueueCountReply(reply);
}

app::OrderFlowState NetHelper::processGetQueueCountReply(QNetworkReply *reply)
{
    return orderFlowImpl->processGetQueueCountReply(reply);
}

QString NetHelper::getCommitSeatStr()
{
    return orderFlowImpl->getCommitSeatStr();
}

QString NetHelper::getCommitBedStr()
{
    return orderFlowImpl->getCommitBedStr();
}

app::OrderFlowState NetHelper::confirmSingle()
{
    return orderFlowImpl->confirmSingle();
}

void NetHelper::confirmSingleReply(QNetworkReply *reply)
{
    orderFlowImpl->confirmSingleReply(reply);
}

app::OrderFlowState NetHelper::processConfirmSingleReply(QNetworkReply *reply)
{
    return orderFlowImpl->processConfirmSingleReply(reply);
}

app::OrderFlowState NetHelper::confirmSingleForQueue()
{
    return orderFlowImpl->confirmSingleForQueue();
}

void NetHelper::confirmSingleForQueueReply(QNetworkReply *reply)
{
    orderFlowImpl->confirmSingleForQueueReply(reply);
}

app::OrderFlowState NetHelper::processConfirmSingleForQueueReply(QNetworkReply *reply)
{
    return orderFlowImpl->processConfirmSingleForQueueReply(reply);
}

app::OrderFlowState NetHelper::startOrderWaitingQueue()
{
    return orderFlowImpl->startOrderWaitingQueue();
}

void NetHelper::displayWaitTime()
{
    orderFlowImpl->displayWaitTime();
}

void NetHelper::queryOderWaitTime()
{
    orderFlowImpl->queryOderWaitTime();
}

void NetHelper::queryOderWaitTimeReply(QNetworkReply *reply)
{
    orderFlowImpl->queryOderWaitTimeReply(reply);
}

app::OrderFlowState NetHelper::resultOrderForDcQueue()
{
    return orderFlowImpl->resultOrderForDcQueue();
}

app::OrderFlowState NetHelper::requestOrderResult()
{
    return orderFlowImpl->requestOrderResult();
}

void NetHelper::resultOrderForDcQueueReply(QNetworkReply *reply)
{
    orderFlowImpl->resultOrderForDcQueueReply(reply);
}

app::OrderFlowState NetHelper::processResultOrderForDcQueueReply(QNetworkReply *reply)
{
    return orderFlowImpl->processResultOrderForDcQueueReply(reply);
}

void NetHelper::mayFrozenCurrentTrain(const QString &dispMsg)
{
    orderFlowImpl->mayFrozenCurrentTrain(dispMsg);
}

app::OrderFlowState NetHelper::completeOrderSuccess()
{
    return orderFlowImpl->completeOrderSuccess();
}

void NetHelper::showCandidateWarn(const QString &face_check_code, bool is_show_qrcode)
{
    orderFlowImpl->showCandidateWarn(face_check_code, is_show_qrcode);
}

void NetHelper::cleanupCandidateFailure()
{
    orderFlowImpl->cleanupCandidateFailure();
}

void NetHelper::candidateEntry(const struct CandidateDateInfo &dInfo)
{
    orderFlowImpl->candidateEntry(dInfo);
}

app::CandidateFlowState NetHelper::chechFace(const struct CandidateDateInfo &dInfo)
{
    return orderFlowImpl->chechFace(dInfo);
}

void NetHelper::checkFaceReply(QNetworkReply *reply)
{
    orderFlowImpl->checkFaceReply(reply);
}

app::CandidateFlowState NetHelper::processCheckFaceReply(QNetworkReply *reply)
{
    return orderFlowImpl->processCheckFaceReply(reply);
}

app::CandidateFlowState NetHelper::submitCandidateOrderRequest()
{
    return orderFlowImpl->submitCandidateOrderRequest();
}

void NetHelper::submitCandidateOrderRequestReply(QNetworkReply *reply)
{
    orderFlowImpl->submitCandidateOrderRequestReply(reply);
}

app::CandidateFlowState NetHelper::processSubmitCandidateOrderRequestReply(QNetworkReply *reply)
{
    return orderFlowImpl->processSubmitCandidateOrderRequestReply(reply);
}

app::CandidateFlowState NetHelper::passengerInitApi()
{
    return orderFlowImpl->passengerInitApi();
}

void NetHelper::passengerInitApiReply(QNetworkReply *reply)
{
    orderFlowImpl->passengerInitApiReply(reply);
}

app::CandidateFlowState NetHelper::processPassengerInitApiReply(QNetworkReply *reply)
{
    return orderFlowImpl->processPassengerInitApiReply(reply);
}

app::CandidateFlowState NetHelper::getCandidateQueueNum()
{
    return orderFlowImpl->getCandidateQueueNum();
}

void NetHelper::getCandidateQueueNumReply(QNetworkReply *reply)
{
    orderFlowImpl->getCandidateQueueNumReply(reply);
}

app::CandidateFlowState NetHelper::processGetCandidateQueueNumReply(QNetworkReply *reply)
{
    return orderFlowImpl->processGetCandidateQueueNumReply(reply);
}

app::CandidateFlowState NetHelper::startCandidateDiffDateQueries()
{
    return orderFlowImpl->startCandidateDiffDateQueries();
}

QString NetHelper::generateCandidateTicketInfo()
{
    return orderFlowImpl->generateCandidateTicketInfo();
}

app::CandidateFlowState NetHelper::confirmHB()
{
    return orderFlowImpl->confirmHB();
}

void NetHelper::confirmHBReply(QNetworkReply *reply)
{
    orderFlowImpl->confirmHBReply(reply);
}

app::CandidateFlowState NetHelper::processConfirmHBReply(QNetworkReply *reply)
{
    return orderFlowImpl->processConfirmHBReply(reply);
}

app::CandidateFlowState NetHelper::requestCandidateQueue()
{
    return orderFlowImpl->requestCandidateQueue();
}

void NetHelper::candidateQueryQueueReply(QNetworkReply *reply)
{
    orderFlowImpl->candidateQueryQueueReply(reply);
}

app::CandidateFlowState NetHelper::processCandidateQueryQueueReply(QNetworkReply *reply)
{
    return orderFlowImpl->processCandidateQueryQueueReply(reply);
}

void NetHelper::sendMail()
{
    orderFlowImpl->sendMail();
}

void NetHelper::sendCandidateMail()
{
    orderFlowImpl->sendCandidateMail();
}

app::CandidateFlowState NetHelper::prepareCandidateSuccess(const QString &reserve_no)
{
    return orderFlowImpl->prepareCandidateSuccess(reserve_no);
}

app::CandidateFlowState NetHelper::completeExistingCandidateSuccess()
{
    return orderFlowImpl->completeExistingCandidateSuccess();
}

app::CandidateFlowState NetHelper::completeCandidateSuccess(const QString &reserve_no)
{
    return orderFlowImpl->completeCandidateSuccess(reserve_no);
}

NetHelper *NetHelper::instance()
{
    static NetHelper nh;
    return &nh;
}

void NetHelper::setHeader(const QUrl &url, QNetworkRequest &request)
{
    networkAdapter.setHeaders(request, url, refererUrl);
    refererUrl = url;
}

void NetHelper::setHeader2(const QUrl &url, QNetworkRequest &request)
{
    networkAdapter.setHeaders(request, url, refererUrl, true);
    refererUrl = url;
}

void NetHelper::post(const QUrl &url, ReqParam &param, NetHelper::replyCallBack rcb, QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
#ifdef HAS_CDN
    if (url.host() == _("kyfw.12306.cn")) {
        QString mainCdn = cdn.getMainCdn();
        if (!mainCdn.isEmpty()) {
            request.setIpAddress(mainCdn);
            //qDebug() << "main cdn: " << mainCdn;
        }
    }

    request.setPeerVerifyName(url.host());
#endif
    setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toUtf8(), it->second.toUtf8());
    }
    param.finish();
    QNetworkReply *reply = networkAdapter.post(
        request, param.get().toUtf8(),
        [this, rcb](QNetworkReply *finishedReply) { (this->*rcb)(finishedReply); });
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
}

void NetHelper::post(const QUrl &url, ReqParam &param, NetHelper::replyCallBack rcb)
{
    QList<std::pair<QString, QString>> headers;
    post(url, param, rcb, headers);
}

void NetHelper::anyPost(const QUrl &url, ReqParam &param, NetHelper::replyCallBack rcb)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    param.finish();
    QNetworkReply *reply = networkAdapter.post(
        request, param.get().toUtf8(),
        [this, rcb](QNetworkReply *finishedReply) { (this->*rcb)(finishedReply); });
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
}

void NetHelper::get(const QUrl &url, replyCallBack rcb, QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType)
{
    getWithHandler(url,
                   [this, rcb](QNetworkReply *reply) { (this->*rcb)(reply); },
                   headers, queryType);
}

void NetHelper::getWithHandler(const QUrl &url,
                               const NetworkAdapter::ReplyHandler &handler,
                               QList<std::pair<QString, QString>> &headers,
                               enum QUERYTYPE queryType)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    request.setAttribute(QNetworkRequest::User, queryType);
#ifdef HAS_CDN
    if (url.host() == _("kyfw.12306.cn")) {
        QString mainCdn = cdn.getMainCdn();
        if (!mainCdn.isEmpty()) {
            request.setIpAddress(mainCdn);
        }
    }
    request.setPeerVerifyName(url.host());
    //qDebug() << request.ipAddress();
#endif
    setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    QNetworkReply *reply = networkAdapter.get(request, handler);
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
}

void NetHelper::get(const QUrl &url, replyCallBack rcb)
{
    QList<std::pair<QString, QString>> headers;
    get(url, rcb, headers, EQUERYDEFAULT);
}

void NetHelper::get(const QUrl &url, replyCallBack rcb, enum QUERYTYPE queryType)
{
    QList<std::pair<QString, QString>> headers;
    get(url, rcb, headers, queryType);
}

void NetHelper::get2(const QUrl &url, replyCallBack rcb, QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
#ifdef HAS_CDN
    static int reqCount;
    if (reqCount++ < 16) {
        request.setIpAddress(cdn.getCurCdn());
    } else {
        QString cur = cdn.getCurCdn();
        QString next = cdn.getNextCdn();
        if (!next.isEmpty()) {
            request.setIpAddress(next);
            if (cur != next) {
                networkAdapter.clearSecondaryConnectionCache();
            }
        }
        reqCount = 0;
    }
    request.setPeerVerifyName(url.host());
    //qDebug() << request.ipAddress();
#endif
    setHeader2(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    QNetworkReply *reply = networkAdapter.get(
        request, [this, rcb](QNetworkReply *finishedReply) { (this->*rcb)(finishedReply); },
        true);
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
}

void NetHelper::get2(const QUrl &url, replyCallBack rcb)
{
    QList<std::pair<QString, QString>> headers;
    get2(url, rcb, headers);
}

QNetworkReply *NetHelper::anyGet(const QUrl &url, replyCallBack rcb)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    request.setRawHeader("upgrade-insecure-", "1");
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    return networkAdapter.get(
        request, [this, rcb](QNetworkReply *finishedReply) { (this->*rcb)(finishedReply); },
        true);
}

QNetworkReply *NetHelper::anyGet(const QUrl &url, replyCallBack rcb,
                                 QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    request.setRawHeader("User-Agent", USERAGENT);
    return networkAdapter.get(
        request, [this, rcb](QNetworkReply *finishedReply) { (this->*rcb)(finishedReply); },
        true);
}

void NetHelper::resetRefererUrl()
{
    refererUrl.setUrl(_("https://kyfw.12306.cn/otn/view/index.html"));
}

int NetHelper::caculateRTTDelay(QNetworkReply *reply, enum QNetworkReply::NetworkError errorNo)
{
    qint64 sample = rttMap.value(reply);
    rttMap.remove(reply);
    if (reply->request().url().host() != _("kyfw.12306.cn")) {
        return -1;
    }
    if (errorNo != QNetworkReply::NoError) {
        emit networkQualityUpdated(-1);
        //rttSamples.clear();
        return -1;
    }
    if (sample) {
        QDateTime time = QDateTime::currentDateTime();
        int rttDelay = time.toMSecsSinceEpoch() - sample;
        rttSamples.append(rttDelay);
        emit networkQualityUpdated(rttDelay);
        return rttDelay;
    }
    /*int size = rttSamples.size();

    if (size > 3) {
        int caculSize = size;
        for (int i = 0; i < size; i++) {
            if (rttSamples[i] == -1) {
                caculSize--;
                continue;
            }
            rttDelay += rttSamples[i];
        }
        rttDelay /= caculSize;
        rttDelay >>= 1;
        emit networkQualityUpdated(rttDelay);
        rttSamples.clear();
    }*/
    //emit networkQualityUpdated(rttDelay);
    return 0;
}

int NetHelper::checkReplyOk(QNetworkReply *reply)
{
    enum QNetworkReply::NetworkError errorNo = reply->error();

    if (errorNo != QNetworkReply::NoError) {
        emit logMessage(QStringLiteral("%1: 请求响应异常，错误号：%2，错误详情：%3")
                            .arg(reply->request().url().url()).arg(errorNo).arg(reply->errorString()));
        if (errorNo == QNetworkReply::HostNotFoundError ||
            errorNo == QNetworkReply::TimeoutError ||
            errorNo == QNetworkReply::UnknownNetworkError) {
            emit logMessage(_("网络异常，请检查网络连接！"));
            netStatInc(ENETERR);
        }
        caculateRTTDelay(reply, errorNo);
        qDebug() << QStringLiteral("%1: 请求响应异常，错误号：%2，错误详情：%3")
                            .arg(reply->request().url().url()).arg(errorNo).arg(reply->errorString());
        return -1;
    }
    caculateRTTDelay(reply, errorNo);

    QVariant statusCode =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);

    int statusCodeInt = statusCode.toInt();
    if (statusCodeInt == 301 || statusCodeInt == 302)
    {
        // The target URL if it was a redirect:
        QString redirectionTargetUrl =
            reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toString();
        QUrl url(redirectionTargetUrl);
        QList<std::pair<QString, QString>> headers;
        getWithHandler(url, networkAdapter.handlerFor(reply), headers, EQUERYDEFAULT);
        qDebug() << "redirect to " << redirectionTargetUrl;
    } else if (statusCodeInt != 200) {
        emit logMessage(QStringLiteral("请求(%1)服务器HTTP状态码返回错误(%2)").arg(reply->request().url().url()).arg(statusCodeInt));
        qDebug() << QStringLiteral("请求(%1)服务器HTTP状态码返回错误(%2)").arg(reply->request().url().url()).arg(statusCodeInt);
        netStatInc(EBADREPLY);
        return -1;
    }

    return 0;
}

int NetHelper::replyIsOk(QNetworkReply *reply, QVariantMap &varMap)
{
    if (checkReplyOk(reply) < 0)
        return -1;

    QJsonParseError error;
    QByteArray content = reply->readAll();
    QJsonDocument jsonDoc;

    QByteArray contentType = reply->rawHeader(_("Content-Type").toLatin1());

    if (contentType.startsWith("application/json")) {
        jsonDoc = QJsonDocument::fromJson(content, &error);
        if (error.error != QJsonParseError::NoError || jsonDoc.isNull()) {
            emit logMessage(QStringLiteral("服务器返回数据JSON解析错误，错误位置：%1，错误码：%2，错误描述：%3")
                                .arg(error.offset).arg(error.error).arg(error.errorString()));
            qDebug() << content;
            netStatInc(EBADREPLY);
            return -1;
        }
    } else {
        //emit logMessage(QStringLiteral("服务器返回错误"));
        varMap.insert(_("data"), content);
        varMap.insert(_("Content-Type"), contentType);
        QString s = QString::fromUtf8(content);
        if (s.contains(_("网络可能存在问题，请您重试一下"))) {
            emit logMessage(_("%1: 12306响应异常，可能此设备已暂时被限制访问").arg(reply->request().url().url()));
            qDebug() << _("%1: 12306响应异常，可能此设备已暂时被限制访问").arg(reply->request().url().url());
        }
        netStatInc(EBADREPLY);
        return -1;
    }

    varMap = jsonDoc.toVariant().toMap();
    return 0;
}

// Only care about Set-Cookie header
void NetHelper::ignoreReply(QNetworkReply *reply)
{
    checkReplyOk(reply);
}

void NetHelper::getPassengerInfo()
{
    QUrl url(QStringLiteral(GETPASSENGERINFODTOS));
    ReqParam param;
    param.put("_json_attr", "");

    post(url, param, &NetHelper::getPassengerInfoReply);
}

void NetHelper::getPassengerInfoReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0)
        return;
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        emit logMessage(_("获取乘车人失败，status为false"));
        return;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        emit logMessage(_("获取乘车人失败，数据为空"));
        return;
    }
    bool isExist = data[QStringLiteral("isExist")].toBool();
    if (!isExist) {
        QString exMsg = data[_("exMsg")].toString();
        if (!exMsg.isEmpty()) {
            emit logMessage(_("获取乘车人失败，原因：%1").arg(exMsg));
        }
        bool noLogin = data[_("noLogin")].toBool();
        if (noLogin) {
            emit passengerDialogHideRequested();
            emit loginExpired();
        }
        return;
    }
    QVariantList list = data[QStringLiteral("normal_passengers")].toList();
    if (list.isEmpty()) {
        emit logMessage(_("乘车人列表为空"));
        return;
    }
    //qDebug() << list;

    const QStringList selectedPassengers = grabSelection.passengerNames;
    SessionData &sessionData = sessionData_;
    sessionData.passenger.clear();
    QStringList selectedPassengerItems;
    QStringList unselectedPassengerItems;

    foreach (auto i, list) {
        QVariantMap map = i.toMap();
        PassengerInfo pinfo;

        pinfo = sessionData.setPassengerInfo(map);
        sessionData.passenger.push_back(pinfo);

        if (selectedPassengers.contains(pinfo.passName)) {
            selectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
        } else {
            unselectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
        }
    }
    sessionData.djPassenger.clear();
    list = data[_("dj_passengers")].toList();
    if (!list.isEmpty()) {
        foreach (auto i, list) {
            QVariantMap map = i.toMap();
            PassengerInfo pinfo;

            pinfo = sessionData.setPassengerInfo(map);
            sessionData.djPassenger.push_back(pinfo);
            if (selectedPassengers.contains(pinfo.passName)) {
                selectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
            } else {
                unselectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
            }
        }
    }
    emit passengerListsUpdated(selectedPassengerItems, unselectedPassengerItems);
    QString message = data[QStringLiteral("notify_for_gat")].toString();
    if (!message.isEmpty()) {
        emit messageBoxRequested(InformationMessage, _("温馨提示"), message);
    }
}

void NetHelper::getStationNameTxt()
{
    QUrl url(_(STATIONNAMEURL STATIONNAMEVERSION));

    get(url, &NetHelper::getStationNameTxtReply);
}

void NetHelper::getStationNameTxtReply(QNetworkReply *reply)
{
    if (checkReplyOk(reply) < 0) {
        return;
    }
    QByteArray text = reply->readAll();

    if (!text.isEmpty()) {
        emit stationNamesReceived(text);
        const QString fileName = sessionData().stationNameFilePath();
        if (!QFile::exists(fileName)) {
            saveStationNameFile(fileName, text);
        }
    }
}

void NetHelper::saveStationNameFile(const QString &fileName, const QByteArray &text)
{
    QFile file(fileName);

    if (file.open(QFile::WriteOnly)) {
        file.write(text);
        file.close();
    } else {
        qWarning() << "Could not open file " << file.fileName() << " to write";
    }
}

bool NetHelper::queryFrozenTrain(const QString &trainDesc)
{
    return frozenTrain.queryTrainIsFrozen(trainDesc);
}

// 起售查询
void NetHelper::queryScName(const QString &staCode)
{
    QUrl url(_(QUERYSCNAME));
    ReqParam param;
    param.put(_("station_telecode"), staCode);
    post(url, param, &NetHelper::queryScNameReply);
}

void NetHelper::queryScNameReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        return;
    }
    emit saleTimeDataReceived(varMap);
}

void NetHelper::queryAllCacheSaleTime()
{
    QUrl url(_(QUERYALLCACHESALETIME));
    ReqParam param;
    post(url, param, &NetHelper::queryAllCacheSaleTimeReply);
}

void NetHelper::queryAllCacheSaleTimeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        return;
    }
    emit allSaleTimeDataReceived(varMap);
}

void NetHelper::queryLcTime(const QString &staCode, const QString &date)
{
    QUrl url(_(QUERYLCTIME));
    ReqParam param;
    param.put(_("from_station_telecode"), staCode);
    param.put(_("trainDate"), date);
    post(url, param, &NetHelper::queryLcTimeReply);
}

void NetHelper::queryLcTimeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        return;
    }
    emit lcTimeDataReceived(varMap);
}

// 通知
void NetHelper::sendWxNotify(const QString &sendKey, const QString &msg)
{
    QUrl url(_("https://sctapi.ftqq.com/") + sendKey + _(".send"));
    ReqParam param;
    param.put(_("title"), _("云映状态通知").toUtf8().toPercentEncoding());
    param.put(_("desp"), msg.toUtf8().toPercentEncoding());
    param.put(_("short"), _("您有一条需要关注的消息").toUtf8().toPercentEncoding());
    anyPost(url, param, &NetHelper::sendWxNotifyReply);
}

void NetHelper::sendWxNotifyReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        emit logMessage(_("消息发送失败：未知原因"));
        return;
    }

    emit wxNotifyReplyReceived(varMap);
}

void NetHelper::queryWxNotifyStatus(const QString &pushId, const QString &readKey)
{
    QUrl url(_("https://sctapi.ftqq.com/push?id=") + pushId + _("&readkey=") + readKey);
    anyGet(url, &NetHelper::queryWxNotifyStatusReply);
}

void NetHelper::queryWxNotifyStatusReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        emit logMessage(_("消息发送失败：未知原因"));
        return;
    }
    emit wxNotifyStatusReceived(varMap);
}

NetHelper::~NetHelper()
{
    delete queryTicketImpl;
    delete orderFlowImpl;
    delete capSnapTimer;
    delete rttDelayTimer;
    delete keepLoginTimer;
    for (int i = 0; i < tempFilesList.size(); i++) {
        delete tempFilesList[i].first;
    }
}
