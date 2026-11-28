#include "net/orderflow/orderflowimpl.h"
#include "core/domain/train_description.h"
#include "core/data/appdata.h"
#include "12306.h"
#include "core/analysis/analysis.h"
#include "core/protocol/traininfoparser.h"

#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QTimer>

#include <algorithm>
#include <climits>

using namespace app;

#define _ QStringLiteral

OrderFlowImpl::OrderFlowImpl(NetHelper &owner)
    : owner(owner),
      sessionData(owner.sessionData()),
      configData(AppConfig::instance().data()),
      orderFlow(owner.orderFlow),
      candidateFlow(owner.candidateFlow),
      grabSelection(owner.grabSelection),
      pendingCandidateDates(owner.pendingCandidateDates),
      queryOrderTimer(owner.queryOrderTimer),
      queryCandidateTimer(owner.queryCandidateTimer),
      orderWaitTime(owner.orderWaitTime),
      nextRequestOrderStatusTime(owner.nextRequestOrderStatusTime),
      waitOrderInfo(owner.waitOrderInfo),
      frozenTrain(owner.frozenTrain),
      queryLeftTicketUrl(owner.queryLeftTicketUrl),
      chooseSeat(owner.chooseSeat),
      canChooseSeats(owner.canChooseSeats),
      canChooseBeds(owner.canChooseBeds),
      isCanChooseMid(owner.isCanChooseMid)
{
    configureOrderMachines();
}

void OrderFlowImpl::configureOrderMachines()
{
    // 状态机自己决定下一步；这里只给已有的边挂动作，动作只报告这一步成功或失败。
    auto onOrder = [this](app::OrderFlowState from, app::OrderFlowState to,
                          const app::OrderFlow::Action &action) {
        orderFlow.setAction(from, to, action);
    };
    auto onCandidate = [this](app::CandidateFlowState from, app::CandidateFlowState to,
                              const app::CandidateFlow::Action &action) {
        candidateFlow.setAction(from, to, action);
    };

    const app::OrderFlowState orderEntryStates[] = {
        OrderFlowIdle, OrderFlowSucceeded, OrderFlowFailed, OrderFlowCancelled
    };
    for (app::OrderFlowState state : orderEntryStates) {
        onOrder(state, OrderFlowCheckingUser,
                [this](app::FlowContext &) { return requestCheckUser(); });
    }
    onOrder(OrderFlowCheckingUser, OrderFlowSubmitting,
            [this](app::FlowContext &) { return submitOrderRequest(); });
    onOrder(OrderFlowSubmitting, OrderFlowInitializing,
            [this](app::FlowContext &) { return initDc(); });
    onOrder(OrderFlowInitializing, OrderFlowCheckingOrder,
            [this](app::FlowContext &) { return checkOrderInfo(); });
    onOrder(OrderFlowCheckingOrder, OrderFlowCheckingQueue,
            [this](app::FlowContext &) { return getQueueCount(); });
    onOrder(OrderFlowCheckingOrder, OrderFlowConfirming,
            [this](app::FlowContext &) { return confirmSingle(); });
    onOrder(OrderFlowCheckingQueue, OrderFlowConfirming,
            [this](app::FlowContext &) { return confirmSingleForQueue(); });
    onOrder(OrderFlowConfirming, OrderFlowWaitingQueue,
            [this](app::FlowContext &) { return startOrderWaitingQueue(); });
    onOrder(OrderFlowConfirming, OrderFlowSucceeded,
            [this](app::FlowContext &) { return completeOrderSuccess(); });
    onOrder(OrderFlowWaitingQueue, OrderFlowCheckingResult,
            [this](app::FlowContext &) { return requestOrderResult(); });
    onOrder(OrderFlowCheckingResult, OrderFlowSucceeded,
            [this](app::FlowContext &) { return completeOrderSuccess(); });

    const app::CandidateFlowState candidateEntryStates[] = {
        CandidateFlowIdle, CandidateFlowSucceeded, CandidateFlowFailed,
        CandidateFlowCancelled
    };
    onCandidate(CandidateFlowWaitingDiffDate, CandidateFlowCheckingFace,
                [this](app::FlowContext &) { return chechFace(); });
    for (app::CandidateFlowState state : candidateEntryStates) {
        onCandidate(state, CandidateFlowCheckingFace,
                    [this](app::FlowContext &) { return chechFace(); });
        onCandidate(state, CandidateFlowConfirming,
                    [this](app::FlowContext &) { return confirmHB(); });
    }
    onCandidate(CandidateFlowCheckingFace, CandidateFlowSubmitting,
                [this](app::FlowContext &) { return submitCandidateOrderRequest(); });
    onCandidate(CandidateFlowCheckingFace, CandidateFlowSucceeded,
                [this](app::FlowContext &) { return completeExistingCandidateSuccess(); });
    onCandidate(CandidateFlowSubmitting, CandidateFlowInitializingPassengers,
                [this](app::FlowContext &) { return passengerInitApi(); });
    onCandidate(CandidateFlowInitializingPassengers, CandidateFlowCheckingQueue,
                [this](app::FlowContext &) { return getCandidateQueueNum(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateFlowConfirming,
                [this](app::FlowContext &) { return confirmHB(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateFlowWaitingDiffDate,
                [this](app::FlowContext &) { return startCandidateDiffDateQueries(); });
    onCandidate(CandidateFlowWaitingDiffDate, CandidateFlowConfirming,
                [this](app::FlowContext &) { return confirmHB(); });
    onCandidate(CandidateFlowConfirming, CandidateFlowWaitingQueue,
                [this](app::FlowContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateFlowWaitingQueue,
                [this](app::FlowContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateFlowSucceeded,
                [this](app::FlowContext &) { return completeCandidateSuccess(); });
}

void OrderFlowImpl::setSelectedPassengerNames(const QStringList &names)
{
    grabSelection.passengerNames = names;
}

void OrderFlowImpl::setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                             const QSet<QString> &selectedTrains)
{
    grabSelection.candidateSeatTypes = seatTypes;
    grabSelection.candidateTrains = selectedTrains;
}

void OrderFlowImpl::setSeatSelectionSnapshot(QChar seatType, const QString &seats,
                                         int bedLow, int bedMiddle, int bedHigh)
{
    grabSelection.selectedSeatType = seatType;
    grabSelection.selectedSeats = seats;
    grabSelection.bedCounts[0] = bedLow;
    grabSelection.bedCounts[1] = bedMiddle;
    grabSelection.bedCounts[2] = bedHigh;
}

void OrderFlowImpl::applyOrderEvent(app::OrderEvent event)
{
    orderFlow.dispatch(event, orderContext);
}

void OrderFlowImpl::applyCandidateEvent(app::CandidateEvent event)
{
    candidateFlow.dispatch(event, candidateContext);
}

bool OrderFlowImpl::isOrderFlow(app::OrderFlowState state) const
{
    if (orderFlow.state() != state) {
        qWarning() << "Ignored order callback in state"
                   << static_cast<int>(orderFlow.state()) << "expected"
                   << static_cast<int>(state);
        return false;
    }
    return true;
}

bool OrderFlowImpl::isCandidateFlow(app::CandidateFlowState state) const
{
    if (candidateFlow.state() != state) {
        qWarning() << "Ignored candidate callback in state"
                   << static_cast<int>(candidateFlow.state()) << "expected"
                   << static_cast<int>(state);
        return false;
    }
    return true;
}

void OrderFlowImpl::stopTicketFlows()
{
    if (orderFlow.isActive()) {
        applyOrderEvent(app::OrderEvent::Cancelled);
    }
    if (candidateFlow.isActive()) {
        applyCandidateEvent(app::CandidateEvent::Cancelled);
    }
    if (queryOrderTimer) {
        queryOrderTimer->stop();
        delete queryOrderTimer;
        queryOrderTimer = nullptr;
    }
    if (queryCandidateTimer) {
        queryCandidateTimer->stop();
        delete queryCandidateTimer;
        queryCandidateTimer = nullptr;
    }
}

void OrderFlowImpl::queryDiffDateTicket(const QString &date)
{
    QUrl url;
    UserConfig &uc = configData.getUserConfig();
    QString args;

    args = _("?leftTicketDTO.train_date=%1"
                "&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
                .arg(date, uc.staFromCode, uc.staToCode);
    url.setUrl(queryLeftTicketUrl + args);

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    owner.get2(url, [this](QNetworkReply *reply) { queryDiffDateTicketReply(reply); }, headers);
}

void OrderFlowImpl::queryDiffDateTicketReply(QNetworkReply *reply)
{
    applyCandidateEvent(processDiffDateTicketReply(reply));
}

app::CandidateEvent OrderFlowImpl::processDiffDateTicketReply(QNetworkReply *reply)
{
    if (!isCandidateFlow(CandidateFlowWaitingDiffDate)) {
        return app::CandidateEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    //qDebug() << varMap;
    SessionData *sd = &this->sessionData;
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        sd->candidateRunStatus = EGETDIFFDATEDATAFAILED;
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    QNetworkRequest req = reply->request();
    QUrl url = req.url();
    QString date;
    for (auto &d : sd->candidateInfo.diffDateTrain) {
        if (url.url().contains(d.date)) {
            d.hasUpdate = true;
            date = d.date;
            break;
        }
    }
    if (date.isEmpty()) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }

    QVariantMap stationMap = data[_("map")].toMap();

    if (stationMap.isEmpty()) {
        sd->runStatus = EGETDIFFDATEDATAFAILED;
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    QVariantList resultList = data[_("result")].toList();
    if (resultList.isEmpty()) {
        sd->runStatus = EGETDIFFDATEDATAFAILED;
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    QVector<QStringList> allTrain;
    TrainInfoParseOptions parseOptions;
    parseOptions.minimumFields = ESEATTYPES;
    parseOptions.requireSecret = true;
    parseOptions.requireTrainCode = true;
    for (const QStringList &trainInfo : TrainInfoParser::parseList(resultList, parseOptions)) {
        if (configData.candidateSetting.isCandidate) {
            allTrain.push_back(trainInfo);
        }
    }

    struct CandidateDateInfo dInfo;
    dInfo.date = date;
    dInfo.hasUpdate = true;

    if (!allTrain.isEmpty()) {
        core::SelectionContext selection;
        selection.seatTypes = grabSelection.candidateSeatTypes;
        selection.passengers = QStringList(sd->candidateInfo.passengers.cbegin(),
                                            sd->candidateInfo.passengers.cend());
        selection.grabSetting = configData.grabSetting;
        selection.candidateSetting = configData.candidateSetting;
        selection.isTrainFrozen = [this](const QString &trainLabel) {
            return owner.queryFrozenTrain(trainLabel);
        };
        selection.log = [this](const QString &message) { owner.logMessage(message); };
        selection.addCandidateSeatType = [this, sd](QChar code) {
            if (!sd->candidateInfo.allSeatType.contains(code)) {
                sd->candidateInfo.allSeatType.append(code);
            }
        };
        Analysis ana(allTrain, selection);
        QStringList messages;
        ana.mayCandidate(stationMap, date, grabSelection.candidateSeatTypes,
                         grabSelection.candidateTrains, messages, &dInfo);
        for (const QString &message : messages) {
            owner.logMessage(message);
        }
    }
    bool foundDate = false;
    bool allDatesUpdated = true;
    for (auto &candidateDate : sd->candidateInfo.diffDateTrain) {
        if (candidateDate.date == dInfo.date) {
            candidateDate = dInfo;
            foundDate = true;
        }
        if (!candidateDate.hasUpdate) {
            allDatesUpdated = false;
        }
    }
    if (!foundDate) {
        owner.logMessage(_("候补日期信息不存在"));
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    return allDatesUpdated ? app::CandidateEvent::Succeeded : app::CandidateEvent::None;
}

void OrderFlowImpl::checkUser()
{
    // 一轮下单开始：把这次流程的身份与令牌放进上下文，后面的动作都从这里取。
    orderContext.clear();
    orderContext.sessionId = sessionData.getUamtk();
    orderContext.token = sessionData.submitTicketInfo.repeatSubmitToken;
    applyOrderEvent(app::OrderEvent::Begin);
}

bool OrderFlowImpl::requestCheckUser()
{
    QUrl url(QStringLiteral(LOGINCHECKUSER));
    ReqParam param;
    param.put(_("_json_att"), _(""));

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    owner.post(url, param, [this](QNetworkReply *reply) { checkUserReply(reply); }, headers);
    owner.logMessage(_("正在校验登陆状态..."));
    qDebug() << __FUNCTION__;
    return true;
}

void OrderFlowImpl::checkUserReply(QNetworkReply *reply)
{
    applyOrderEvent(processCheckUserReply(reply));
}

app::OrderEvent OrderFlowImpl::processCheckUserReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowCheckingUser)) {
        return app::OrderEvent::None;
    }
    QVariantMap varMap;
    qDebug() << __FUNCTION__;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupOrderFailure();
        QByteArray b = varMap[_("data")].toByteArray();
        if (!b.isEmpty()) {
            QString s = QString::fromUtf8(b);
            if (s.contains(_("/otn/login/init"))) {
                owner.logMessage(_("当前登陆状态已失效，需要重新登陆"));
                owner.grabToggleRequested();
                owner.getLoginConf();
            }
        }
        return app::OrderEvent::Failed;
    }

    //qDebug() << varMap;
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        cleanupOrderFailure();
        qDebug() << "data is empty";
        return app::OrderEvent::Failed;
    }
    bool flag = data[QStringLiteral("flag")].toBool();
    if (!flag) {
        cleanupOrderFailure();
        owner.getLoginConf();
        owner.logMessage(_("当前登陆状态已失效，需要重新登陆"));
        owner.grabToggleRequested();
        qDebug() << "flag is false";
        return app::OrderEvent::Failed;
    }

    return app::OrderEvent::Succeeded;
}

bool OrderFlowImpl::initDc()
{
    QUrl url = QStringLiteral(INITDC);
    ReqParam param;
    owner.post(url, param, [this](QNetworkReply *reply) { initDcReply(reply); });
    qDebug() << __FUNCTION__;
    return true;
}

void OrderFlowImpl::initDcReply(QNetworkReply *reply)
{
    applyOrderEvent(processInitDcReply(reply));
}

app::OrderEvent OrderFlowImpl::processInitDcReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowInitializing)) {
        return app::OrderEvent::None;
    }
    if (owner.checkReplyOk(reply) < 0) {
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    QString text = QString::fromUtf8(reply->readAll());
    //qDebug() << text;
    SessionData *sd = &this->sessionData;
    QString tokenRemaind = _("globalRepeatSubmitToken = '");
    QString ticketInfoForPassengerForm = _("ticketInfoForPassengerForm");
    int beginPos = text.indexOf(ticketInfoForPassengerForm);
    QStringList tokenList = {
        _("'purpose_codes':'"),
        _("'train_location':'"),
        _("'isAsync':'"),
        _("'key_check_isChange':'"),
        _("'leftTicketStr':'")
    };
    QString result;

    int tokenPos = text.indexOf(tokenRemaind);
    if (tokenPos != -1) {
        int tokenEndPos = text.indexOf('\'', tokenPos + tokenRemaind.length());
        if (tokenEndPos != -1) {
            sd->submitTicketInfo.repeatSubmitToken = text.sliced(tokenPos + tokenRemaind.length(),
                                                                 tokenEndPos - (tokenPos + tokenRemaind.length()));
            qDebug() << sd->submitTicketInfo.repeatSubmitToken;
        }
    }

    sd->submitTicketInfo.purposeCodes.clear();
    sd->submitTicketInfo.trainLocation.clear();
    sd->submitTicketInfo.keyCheckIsChange.clear();
    sd->submitTicketInfo.leftTicketStr.clear();

    for (auto &token : tokenList) {
        tokenPos = text.indexOf(token, beginPos);
        if (tokenPos != -1) {
            int tokenEndPos = text.indexOf('\'', tokenPos + token.length());
            if (tokenEndPos != -1) {
                result = text.sliced(tokenPos + token.length(),
                                          tokenEndPos - (tokenPos + token.length()));
                if (token == _("'purpose_codes':'")) {
                    sd->submitTicketInfo.purposeCodes = result;
                } else if (token == _("'train_location':'")) {
                    sd->submitTicketInfo.trainLocation = result;
                } else if (token == _("'isAsync':'")) {
                    sd->submitTicketInfo.isAsync = result == "1";
                } else if (token == _("'key_check_isChange':'")) {
                    sd->submitTicketInfo.keyCheckIsChange = result;
                } else if (token == _("'leftTicketStr':'")) {
                    sd->submitTicketInfo.leftTicketStr = result;
                }
                //qDebug() << token << result;
            }
        }
    }

    if (sd->submitTicketInfo.repeatSubmitToken.isEmpty() ||
        sd->submitTicketInfo.purposeCodes.isEmpty() ||
        sd->submitTicketInfo.trainLocation.isEmpty() ||
        sd->submitTicketInfo.leftTicketStr.isEmpty()) {
        owner.logMessage(_("下单失败，无法从服务器获取指定的参数！"));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    return app::OrderEvent::Succeeded;
}

void OrderFlowImpl::handleError()
{
    applyOrderEvent(app::OrderEvent::Failed);
    cleanupOrderFailure();
}

void OrderFlowImpl::cleanupOrderFailure()
{
    if (queryOrderTimer) {
        queryOrderTimer->stop();
        delete queryOrderTimer;
        queryOrderTimer = nullptr;
    }
    sessionData.recoverRunStatus();
    owner.netStatInc(NetHelper::ESUBMITFAILED);
    owner.resetRefererUrl();
}

bool OrderFlowImpl::submitOrderRequest()
{
    QUrl url(QStringLiteral(SUBMITORDERREQUEST));
    ReqParam param;
    SessionData *sd = &this->sessionData;
    param.put(_("secretStr"), sd->submitTicketInfo.secretStr);
    param.put(_("train_date"), sd->submitTicketInfo.date);
    param.put(_("back_train_date"), sd->submitTicketInfo.date);
    param.put(_("tour_flag"), _("dc"));
    param.put(_("purpose_codes"), _("ADULT"));
    param.put(_("query_from_station_name"), sd->submitTicketInfo.fromStationName);
    param.put(_("query_to_station_name"), sd->submitTicketInfo.toStationName);
    param.put(_("bed_level_info"), sd->submitTicketInfo.bedLevelInfo);
    param.put(_("seat_discount_info"), sd->submitTicketInfo.seatDiscountInfo);
    param.put(_("undefined"), _(""));
    param.finish();

    //sessionData.submitTicketInfo.repeatSubmitToken = _("");

    owner.post(url, param, [this](QNetworkReply *reply) { submitOrderRequestReply(reply); });
    owner.logMessage(_("正在提交订单..."));
    //sd->setRunStatus(ESUBMITORDER);
    qDebug() << __FUNCTION__;
    owner.netStatInc(NetHelper::ESUBMIT);
    return true;
}

void OrderFlowImpl::submitOrderRequestReply(QNetworkReply *reply)
{
    applyOrderEvent(processSubmitOrderRequestReply(reply));
}

app::OrderEvent OrderFlowImpl::processSubmitOrderRequestReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowSubmitting)) {
        return app::OrderEvent::None;
    }
    QVariantMap varMap;
    qDebug() << __FUNCTION__;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            if (messages[0].contains(_("\"../view/train_order.html\""))) {
                messages[0].replace(_(".."), _("https://kyfw.12306.cn/otn"));
            }
            owner.logMessage(QStringLiteral("提交订单失败! 错误描述：%1").arg(messages[0]));
        }
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    return app::OrderEvent::Succeeded;
}

bool OrderFlowImpl::checkOrderInfo()
{
    QUrl url(QStringLiteral(CHECKORDERINFO));
    ReqParam param;
    SessionData *sd = &this->sessionData;
    param.put(_("cancel_flag"), _("2"));
    param.put(_("bed_level_order_num"), _("000000000000000000000000000000"));
    param.put(_("passengerTicketStr"), sd->submitTicketInfo.passengerTicketInfo);
    param.put(_("oldPassengerStr"), sd->submitTicketInfo.oldPassengerTicketInfo);
    param.put(_("tour_flag"), _("dc"));
    param.put(_("whatsSelect"), sd->whatsSelect(true, configData.grabSetting) ? "1" : "0");
    param.put(_("sessionId"), _(""));
    param.put(_("sig"), _(""));
    param.put(_("scene"), _("nc_login"));
    param.put(_("_json_att"), _(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    owner.post(url, param, [this](QNetworkReply *reply) { checkOrderInfoReply(reply); });
    owner.logMessage(_("正在校验订单..."));
    //qDebug() << param.get();
    qDebug() << __FUNCTION__;
    return true;
}

void OrderFlowImpl::checkOrderInfoReply(QNetworkReply *reply)
{
    applyOrderEvent(processCheckOrderInfoReply(reply));
}

app::OrderEvent OrderFlowImpl::processCheckOrderInfoReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowCheckingOrder)) {
        return app::OrderEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            owner.logMessage(QStringLiteral("出票失败! 错误描述：%1").arg(messages[0]));
        }
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool submitStatus = data[QStringLiteral("submitStatus")].toBool();
    if (!submitStatus) {
        bool isRelogin = data[QStringLiteral("isRelogin")].toBool();
        if (!isRelogin) {
            bool isNoActive = data[QStringLiteral("isNoActive")].toBool();
            QString errMsg = data[QStringLiteral("errMsg")].toString();
            if (isNoActive) {
                owner.logMessage(errMsg);
            } else {
                bool checkSeatNum = data[QStringLiteral("checkSeatNum")].toBool();
                if (checkSeatNum) {
                    owner.logMessage(QString(QStringLiteral("很抱歉，无法提交您的订单! 原因： %1")).arg(errMsg));
                } else {
                    owner.logMessage(QString(QStringLiteral("出票失败! 原因： %1")).arg(errMsg));
                }
            }
        } else {
            // redirect to BASEURL PUBLICNAME + "view/index.html?random=" + new Date().getTime()
            owner.logMessage(_("当前登陆状态已失效，需要重新登陆"));
            owner.grabToggleRequested();
            owner.getLoginConf();
        }
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    owner.logMessage(_("订单校验完成"));
    //int intervalTime = data[QStringLiteral("ifShowPassCodeTime")].toInt();
    canChooseSeats = data[QStringLiteral("canChooseSeats")].toString() == "Y";
    chooseSeat = data[QStringLiteral("choose_Seats")].toString();
    canChooseBeds = data[QStringLiteral("canChooseBeds")].toString() == "Y";
    isCanChooseMid = data[QStringLiteral("isCanChooseMid")].toString() == "Y";
    SessionData *sd = &this->sessionData;
    if (sd->submitTicketInfo.isAsync) {
        return app::OrderEvent::Succeeded;
    }
    return app::OrderEvent::ReadyToConfirm;
}

bool OrderFlowImpl::getQueueCount()
{
    QUrl url(QStringLiteral(GETQUEUECOUNT));
    ReqParam param;
    SessionData *sd = &this->sessionData;
    // "ddd MMM dd yyyy 00:00:00 GMT+0800 (中国标准时间)"
    QString dateStr = QDate::fromString(sd->submitTicketInfo.date, _("yyyy-MM-dd"))
                          .toString(_("ddd+MMM+dd+yyyy"));
    dateStr.append(_("+00%3A00%3A00+GMT%2B0800+(%E4%B8%AD%E5%9B%BD%E6%A0%87%E5%87%86%E6%97%B6%E9%97%B4)"));
    param.put(_("train_date"), dateStr);
    param.put(_("train_no"), sd->submitTicketInfo.trainNo);
    param.put(_("stationTrainCode"), sd->submitTicketInfo.trainCode);
    param.put(_("seatType"), !sd->submitTicketInfo.submitSeatType.isEmpty() ?
                                 sd->submitTicketInfo.submitSeatType[0].second : _(""));
    param.put(_("fromStationTelecode"), sd->submitTicketInfo.fromStationCode);
    param.put(_("toStationTelecode"), sd->submitTicketInfo.toStationCode);
    param.put(_("leftTicket"), sd->submitTicketInfo.ypDetailInfo);
    param.put(_("purpose_codes"), sd->submitTicketInfo.purposeCodes);
    param.put(_("train_location"), sd->submitTicketInfo.trainLocation);
    param.put(_("_json_att"), _(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    owner.post(url, param, [this](QNetworkReply *reply) { getQueueCountReply(reply); });
    owner.logMessage(_("正在获取实时余票及排队信息..."));
    qDebug() << __FUNCTION__;
    return true;
}

void OrderFlowImpl::getQueueCountReply(QNetworkReply *reply)
{
    applyOrderEvent(processGetQueueCountReply(reply));
}

app::OrderEvent OrderFlowImpl::processGetQueueCountReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowCheckingQueue)) {
        return app::OrderEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            owner.logMessage(QStringLiteral("出票失败! 错误描述：%1").arg(messages[0]));
        }
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool isRelogin = data[QStringLiteral("isRelogin")].toBool();
    if (isRelogin) {
        owner.logMessage(_("当前登陆状态已失效，需要重新登陆"));
        owner.grabToggleRequested();
        owner.getLoginConf();
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    QStringList ticketList = data[_("ticket")].toString().split(',');
    QString disp;
    bool ok;
    SessionData *sd = &this->sessionData;
    QChar c = !sd->submitTicketInfo.submitSeatType.isEmpty() ?
                  sd->submitTicketInfo.submitSeatType[0].second : QChar('0');
    int totalRemain = 0;
    int remain = ticketList[0].toInt(&ok);
    if (ok) {
        disp.append(_("本次列车%1余票%2张").arg(seatTypeCodeToName(c))
                        .arg(remain));
        totalRemain = remain;
    } else {
        disp.append(_("本次列车%1余票%2").arg(seatTypeCodeToName(c),
                        ticketList[0]));
    }
    if (ticketList.length() > 1) {
        remain = ticketList[1].toInt(&ok);
        if (ok) {
            disp.append(_(", 无座余票%1张").arg(remain));
            totalRemain += remain;
            if (totalRemain <= 0) {
                mayFrozenCurrentTrain(_("实时余票为%1张，该车次余票不足，把%2加入冻结列表%3秒")
                                          .arg(totalRemain)
                                          .arg(sd->submitTicketInfo.trainCode)
                                          .arg(configData.grabSetting.frozenSeconds));
            }
        } else {
            disp.append(_(", 无座余票%1").arg(ticketList[1]));
        }
    }
    if (!disp.isEmpty()) {
        owner.logMessage(disp);
    }
    QString op_2 = data[_("op_2")].toString();
    if (op_2 == "true") {
        owner.logMessage(_("目前排队人数已经超过余票张数, 无法下单！"));
        mayFrozenCurrentTrain(_("无法提交订单，该车次余票不足，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    int countT = data[_("countT")].toInt();
    if (countT > 0) {
        owner.logMessage(_("目前排队人数%1人").arg(countT));
    }
    return app::OrderEvent::Succeeded;
}

QString OrderFlowImpl::getCommitSeatStr()
{
    QString selectedSeats;
    SessionData *sd = &this->sessionData;

    if (canChooseSeats && !chooseSeat.isEmpty() &&
        !sd->submitTicketInfo.submitSeatType.isEmpty()) {
        QChar isSame = sd->submitTicketInfo.submitSeatType[0].second;
        int i;
        for (i = 1; i < sd->submitTicketInfo.submitSeatType.size(); i++) {
            if (sd->submitTicketInfo.submitSeatType[i].second != isSame) {
                break;
            }
        }
        if (i == sd->submitTicketInfo.submitSeatType.size() && chooseSeat.contains(isSame)) {
            selectedSeats = grabSelection.selectedSeatType == isSame ?
                                grabSelection.selectedSeats : QString();
            if (selectedSeats.size() > sd->submitTicketInfo.submitSeatType.size() * 2) {
                selectedSeats.truncate(sd->submitTicketInfo.submitSeatType.size() * 2);
                owner.logMessage(_("提交选座%1，实际座位号以系统出票结果为准").arg(selectedSeats));
            } else {
                if (selectedSeats.size() < sd->submitTicketInfo.submitSeatType.size() * 2) {
                    if (selectedSeats.isEmpty()) {
                        owner.logMessage(_("本次席别未选座，将由系统随机分配座位"));
                    } else {
                        owner.logMessage(_("已选座人数少于提交人数，本次提交不选座，将由系统随机分配座位"));
                        selectedSeats.clear();
                    }
                } else {
                    owner.logMessage(_("提交选座%1，实际座位号以系统出票结果为准").arg(selectedSeats));
                }
            }
        } else {
            owner.logMessage(_("本次提交暂不支持选座，如已选座，将忽略"));
        }
    } else {
        owner.logMessage(_("本次列车暂不支持选座，如已选座，将忽略"));
    }

    return selectedSeats;
}

QString OrderFlowImpl::getCommitBedStr()
{
    SessionData *sd = &this->sessionData;
    int commitBeds = 0;
    int bedPos[3];
    QString bedStr;
    QString msg;

    if (canChooseBeds) {
        for (QPair<QString, QChar> &seatType : sd->submitTicketInfo.submitSeatType) {
            if (seatType.second == '3' || seatType.second == '4' ||
                seatType.second == '6' || seatType.second == 'F' ||
                seatType.second == 'I' || seatType.second == 'J') {
                commitBeds++;
            }
        }
        bedPos[0] = grabSelection.bedCounts[0];  // 下铺
        bedPos[1] = grabSelection.bedCounts[1];  // 中铺
        bedPos[2] = grabSelection.bedCounts[2];  // 上铺
        if (!isCanChooseMid) {
            bedPos[1] = 0;
        }
        int choosedBedNum = bedPos[0] + bedPos[1] + bedPos[2];
        if (choosedBedNum && choosedBedNum < commitBeds) {
            owner.logMessage(_("已选铺人数少于提交人数，本次提交不选铺，将由系统随机分配卧铺"));
        } else if (choosedBedNum && commitBeds) {
            if (bedPos[0] < commitBeds) {
                bedStr.append(QString::number(bedPos[0]));
                commitBeds -= bedPos[0];
                if (bedPos[1] < commitBeds) {
                    bedStr.append(QString::number(bedPos[1]));
                    commitBeds -= bedPos[1];
                }
            }
            bedStr.append(QString::number(commitBeds));
            while (bedStr.size() < 3) {
                bedStr.append('0');
            }
            msg.append(_("提交选铺 下铺"));
            // "000" 下铺中铺上铺
            if (bedStr[1] != '0') {
                msg.append(_(" 中铺"));
            }
            if (bedStr[2] != '0') {
                msg.append(_(" 上铺"));
            }
            msg.append(_("，实际选铺以系统出票结果为准"));
            owner.logMessage(msg);
        } else {
            bedStr = _("000");
            owner.logMessage(_("本次席别未选铺，将由系统随机分配卧铺"));
        }
    } else {
        bedStr = _("000");
    }

    return bedStr;
}

bool OrderFlowImpl::confirmSingle()
{
    QUrl url(QStringLiteral(CONFIRMSINGLEFORQUEUE));
    ReqParam param;
    SessionData *sd = &this->sessionData;

    param.put(_("passengerTicketStr"), sd->submitTicketInfo.passengerTicketInfo);
    param.put(_("oldPassengerStr"), sd->submitTicketInfo.oldPassengerTicketInfo);
    param.put(_("purpose_codes"), sd->submitTicketInfo.purposeCodes);
    param.put(_("key_check_isChange"), sd->submitTicketInfo.keyCheckIsChange);
    param.put(_("leftTicketStr"), sd->submitTicketInfo.leftTicketStr.toUtf8().toPercentEncoding());
    param.put(_("train_location"), sd->submitTicketInfo.trainLocation);
    param.put(_("choose_seats"), getCommitSeatStr());
    param.put(_("seatDetailType"), getCommitBedStr());
    param.put(_("is_jy"), _("N"));
    param.put(_("is_cj"), _("N"));
    param.put(_("whatsSelect"), sd->whatsSelect(true, configData.grabSetting) ? _("1") : _("0"));
    param.put(_("roomType"), _("00"));
    param.put(_("dwAll"), _("N"));
    param.put(_("_json_att"), _(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    owner.post(url, param, [this](QNetworkReply *reply) { confirmSingleReply(reply); });
    owner.logMessage(_("正在确认订单..."));
    qDebug() << __FUNCTION__;
    return true;
}

void OrderFlowImpl::confirmSingleReply(QNetworkReply *reply)
{
    applyOrderEvent(processConfirmSingleReply(reply));
}

app::OrderEvent OrderFlowImpl::processConfirmSingleReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowConfirming)) {
        return app::OrderEvent::None;
    }
    QVariantMap varMap;
    SessionData *sd = &this->sessionData;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    //qDebug() << varMap;
    bool status = varMap[_("status")].toBool();
    if (!status) {
        owner.logMessage(_("出票失败! 无法预订本次车票"));
        mayFrozenCurrentTrain(_("无法提交订单，未知错误，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    QVariantMap data = varMap[_("data")].toMap();
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        QString errMsg = data[QStringLiteral("errMsg")].toString();
        owner.logMessage(QStringLiteral("出票失败! 原因：%1").arg(errMsg));
        if (errMsg.startsWith(_("对不起，由于您取消次数过多，今日将不能继续受理您的订票请求"))) {
            owner.grabToggleRequested();
        }
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    owner.logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
    //sessionData.submitTicketInfo.submitSuccess = true;
    return app::OrderEvent::Completed;
}

bool OrderFlowImpl::confirmSingleForQueue()
{
    QUrl url(QStringLiteral(CONFIRMSINGLEFORQUEUE));
    ReqParam param;
    SessionData *sd = &this->sessionData;

    param.put(_("passengerTicketStr"), sd->submitTicketInfo.passengerTicketInfo);
    param.put(_("oldPassengerStr"), sd->submitTicketInfo.oldPassengerTicketInfo);
    param.put(_("purpose_codes"), sd->submitTicketInfo.purposeCodes);
    param.put(_("key_check_isChange"), sd->submitTicketInfo.keyCheckIsChange);
    param.put(_("leftTicketStr"), sd->submitTicketInfo.leftTicketStr.toUtf8().toPercentEncoding());
    param.put(_("train_location"), sd->submitTicketInfo.trainLocation);
    param.put(_("choose_seats"), getCommitSeatStr());
    param.put(_("seatDetailType"), getCommitBedStr());
    param.put(_("is_jy"), _("N"));
    param.put(_("is_cj"), _("Y"));
    param.put(_("encryptedData"), _(""));
    param.put(_("whatsSelect"), sd->whatsSelect(true, configData.grabSetting) ? _("1") : _("0"));
    param.put(_("roomType"), _("00"));
    param.put(_("dwAll"), _("N"));
    param.put(_("_json_att"), _(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    owner.post(url, param, [this](QNetworkReply *reply) { confirmSingleForQueueReply(reply); });
    owner.logMessage(_("正在确认订单..."));
    //qDebug() << param.get();
    qDebug() << __FUNCTION__;
    return true;
}

void OrderFlowImpl::confirmSingleForQueueReply(QNetworkReply *reply)
{
    applyOrderEvent(processConfirmSingleForQueueReply(reply));
}

app::OrderEvent OrderFlowImpl::processConfirmSingleForQueueReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowConfirming)) {
        return app::OrderEvent::None;
    }
    QVariantMap varMap;
    SessionData *sd = &this->sessionData;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    //qDebug() << varMap;
    bool status = varMap[_("status")].toBool();
    if (!status) {
        owner.logMessage(_("出票失败! 无法预订本次车票"));
        mayFrozenCurrentTrain(_("无法提交订单，未知错误，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    QVariantMap data = varMap[_("data")].toMap();
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        QString errMsg = data[QStringLiteral("errMsg")].toString();
        owner.logMessage(QStringLiteral("出票失败! 原因：%1").arg(errMsg));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    bool isAsync = data[_("isAsync")].toBool();
    if (isAsync) {
        return app::OrderEvent::Succeeded;
    } else {
        owner.logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
        //sessionData.submitTicketInfo.submitSuccess = true;
        return app::OrderEvent::Completed;
    }
}

bool OrderFlowImpl::startOrderWaitingQueue()
{
    if (!queryOrderTimer) {
        queryOrderTimer = new QTimer;
        queryOrderTimer->setInterval(1000);
        QObject::connect(queryOrderTimer, &QTimer::timeout, &owner, [this]() { displayWaitTime(); });
        queryOrderTimer->start();
        orderWaitTime = 1;
        nextRequestOrderStatusTime = 1;
    }
    return true;
}

void OrderFlowImpl::displayWaitTime()
{
    if (!isOrderFlow(OrderFlowWaitingQueue)) {
        return;
    }
    if (orderWaitTime == nextRequestOrderStatusTime) {
        queryOderWaitTime();
    }
    QString waitMinStr;
    int minute = orderWaitTime / 60;
    if (minute > 1) {
        waitMinStr.append(_("%1分").arg(minute));
    } else {
        waitMinStr.append(_("1分"));
    }
    if (orderWaitTime > 1)
        --orderWaitTime;
    if (orderWaitTime <= 5) {
        owner.logMessage(_("12306系统正在处理中，请稍等..."));
        if (orderWaitTime <= 0) {
            if (queryOrderTimer) {
                queryOrderTimer->stop();
                delete queryOrderTimer;
                queryOrderTimer = nullptr;
            }
            handleWaitTimeout();
        }
    } else if (orderWaitTime <= 30 * 60) {
        owner.logMessage(_("12306系统正在处理中，最新预估等待时间%1，请耐心等待...").arg(waitMinStr));
    } else {
        owner.logMessage(_("12306系统正在处理中，预计等待时间超过30分钟，请耐心等待..."));
    }
}

void OrderFlowImpl::queryOderWaitTime()
{
    if (!isOrderFlow(OrderFlowWaitingQueue)) {
        return;
    }
    QUrl url(_(QUERYORDERWAITTIME"?random=%1&tourFlag=dc&_json_att=&REPEAT_SUBMIT_TOKEN=%2")
                 .arg(QDateTime::currentMSecsSinceEpoch()/1000)
                 .arg(sessionData.submitTicketInfo.repeatSubmitToken));
    owner.get(url, [this](QNetworkReply *reply) { queryOderWaitTimeReply(reply); });
    qDebug() << __FUNCTION__;
}

void OrderFlowImpl::queryOderWaitTimeReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowWaitingQueue)) {
        return;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0)
        return;
    //qDebug() << varMap;
    waitOrderInfo = varMap[_("data")].toMap();
    bool queryOrderWaitTimeStatus = waitOrderInfo[_("queryOrderWaitTimeStatus")].toBool();
    if (!queryOrderWaitTimeStatus) {
        return;
    }

    int waitTime = waitOrderInfo[_("waitTime")].toInt();
    if (waitTime != -100) {
        orderWaitTime = waitTime;
        int d = waitTime / 1.5;
        d = d > 60 ? 60 : d;
        int n = waitTime - d;
        nextRequestOrderStatusTime = n > 0 ? n : 1;
    }
}

void OrderFlowImpl::handleWaitTimeout()
{
    if (!isOrderFlow(OrderFlowWaitingQueue)) {
        return;
    }
    SessionData *sd = &this->sessionData;

    if (orderWaitTime == -1 || orderWaitTime == -100) {
        applyOrderEvent(app::OrderEvent::Succeeded);
    } else if (orderWaitTime == -2){
        //int errorCode = waitOrderInfo[_("errorCode")].toInt();
        QString msg = waitOrderInfo[_("msg")].toString();
        owner.logMessage(_("订票失败! 原因：%1").arg(msg));
        if (msg.startsWith(_("对不起，由于您取消次数过多，今日将不能继续受理您的订票请求"))) {
            owner.grabToggleRequested();
        }
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        applyOrderEvent(app::OrderEvent::Failed);
    } else if (orderWaitTime == -3) {
        owner.logMessage(_("哎呀,订票失败! 订单已撤销"));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        applyOrderEvent(app::OrderEvent::Failed);
    } else {
        // Redirect to BASEURL PUBLICNAME "view/train_order.html?type=1&random=" + new Date().getTime()
    }
    return;
}

bool OrderFlowImpl::requestOrderResult()
{
    QUrl url(_(RESULTORDERFORDCQUEUE));
    ReqParam param;
    QString orderId = waitOrderInfo[_("orderId")].toString();
    param.put(_("orderSequence_no"), orderId);
    owner.post(url, param, [this](QNetworkReply *reply) { resultOrderForDcQueueReply(reply); });
    return true;
}

void OrderFlowImpl::resultOrderForDcQueueReply(QNetworkReply *reply)
{
    applyOrderEvent(processResultOrderForDcQueueReply(reply));
}

app::OrderEvent OrderFlowImpl::processResultOrderForDcQueueReply(QNetworkReply *reply)
{
    if (!isOrderFlow(OrderFlowCheckingResult)) {
        return app::OrderEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    //qDebug() << varMap;
    bool status = varMap[_("status")].toBool();
    QVariantMap data = varMap[_("data")].toMap();
    if (!status) {
        // status=false 表示本次没有取到有效订单结果。旧代码在这里直接按出票成功返回，
        // 会把未确定的订单当成已出票；按失败处理并保留服务端原因，由抓票流程重试。
        QString errMsg = data[QStringLiteral("errMsg")].toString();
        if (errMsg.isEmpty()) {
            errMsg = varMap[QStringLiteral("messages")].toString();
        }
        owner.logMessage(errMsg.isEmpty() ?
                             _("出票失败! 未查询到订单结果，请尽快到12306官网确认订单状态") :
                             _("出票失败! 原因：%1").arg(errMsg));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(sessionData.submitTicketInfo.trainCode)
                                  .arg(configData.grabSetting.frozenSeconds));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        owner.logMessage(_("出票失败"));
        cleanupOrderFailure();
        return app::OrderEvent::Failed;
    }
    QString orderId = waitOrderInfo[_("orderId")].toString();
    owner.logMessage(_("出票成功! 订单号：%1, 为避免订单超时取消，请您尽快完成支付")
                        .arg(orderId));
    //sessionData.submitTicketInfo.submitSuccess = true;
    return app::OrderEvent::Completed;
}

void OrderFlowImpl::mayFrozenCurrentTrain(const QString &dispMsg)
{
    SessionData *sd = &this->sessionData;

    if (configData.grabSetting.autoFrozenTrain) {
        owner.logMessage(dispMsg);
        frozenTrain.addFrozenTrain(core::trainLabel(sd->submitTicketInfo.trainCode, sd->submitTicketInfo.fromStationName, sd->submitTicketInfo.toStationName),
                                   configData.grabSetting.frozenSeconds);
    }
}

bool OrderFlowImpl::completeOrderSuccess()
{
    //sessionData.runStatus = EIDLE;
    // 结束任务
    SessionData *sd = &this->sessionData;
    sd->lastRunSuccess = true;
    sendMail();
    QString seatDesc;
    for (const auto &seat : sd->submitTicketInfo.submitSeatType) {
        if (!seatDesc.isEmpty()) {
            seatDesc.append(_("、"));
        }
        seatDesc.append(seatTypeCodeToName(seat.second));
    }
    if (seatDesc.isEmpty()) {
        seatDesc = _("未知席别");
    }
    owner.wxNotifyRequested(_("%1 %2 %3 %4 %5 %6 %7 %8 订单出票成功! 为避免订单超时取消，请您尽快完成支付")
                                       .arg(sd->submitTicketInfo.date, sd->submitTicketInfo.trainCode,
                                            sd->submitTicketInfo.fromStationName, sd->submitTicketInfo.toStationName,
                                            sd->submitTicketInfo.fromTime, sd->submitTicketInfo.toTime,
                                            sd->submitTicketInfo.travelTime, seatDesc));
    owner.grabToggleRequested();
    if (configData.generalSetting.playMusic) {
        owner.musicToggleRequested();
    }

    // 调用支付
    if (configData.paySetting.activePay) {
        owner.getMyPublicIp();
        owner.payCheckNew();
    } else {
        owner.resetRefererUrl();
    }
    return true;
}

void OrderFlowImpl::showCandidateWarn(const QString &face_check_code, bool is_show_qrcode)
{
    if (face_check_code == _("01") ||
        face_check_code == _("11")) {
        owner.logMessage(_("证件信息正在审核中，请您耐心等待，审核通过后可继续完成候补操作"));
    } else if (face_check_code == _("03") ||
               face_check_code == _("13")) {
        owner.logMessage(_("证件信息审核失败，请检查所填写的身份信息内容与原证件是否一致"));
    } else if (face_check_code == _("04") ||
               face_check_code == _("14")) {

        if (!is_show_qrcode) {
            owner.logMessage(_("通过人证一致性核验的用户及激活的“铁路畅行”会员可以提交候补需求，"
                              "请您按照操作说明在铁路12306app上完成人证核验"));
        }
    } else if (face_check_code == _("02") ||
               face_check_code == _("12")) {
        owner.logMessage(_("系统忙，请稍后再试！"));
    }
}

void OrderFlowImpl::cleanupCandidateFailure()
{
    if (queryCandidateTimer) {
        queryCandidateTimer->stop();
        delete queryCandidateTimer;
        queryCandidateTimer = nullptr;
    }
    SessionData *sd = &this->sessionData;
    sd->candidateInfo.diffDateTrain.clear();
    sd->candidateInfo.submitSecretStr.clear();
    sd->candidateInfo.allSeatType.clear();
    sd->recoverRunStatus();
    owner.netStatInc(NetHelper::ECANDIDATEFAILED);
    owner.resetRefererUrl();
}

void OrderFlowImpl::candidateEntry(const struct CandidateDateInfo &dInfo)
{
    if (candidateFlow.state() != CandidateFlowIdle &&
        candidateFlow.state() != CandidateFlowFailed &&
        candidateFlow.state() != CandidateFlowSucceeded &&
        candidateFlow.state() != CandidateFlowWaitingDiffDate) {
        return;
    }
    SessionData *sd = &this->sessionData;

    // 每次进入候补流程都从干净的上下文开始，避免上一轮的 reserve_no 残留。
    candidateContext.clear();

    if (sd->candidateInfo.diffDateTrain.isEmpty()) {
        if (dInfo.train.isEmpty() || dInfo.train[0].seatType.isEmpty()) {
            return;
        }
        candidateContext.setValue(_("candidateDate"), QVariant::fromValue(dInfo));
        applyCandidateEvent(app::CandidateEvent::Begin);
    } else {
        for (auto &d : sd->candidateInfo.diffDateTrain) {
            if (d.date == dInfo.date) {
                d = dInfo;
            } else {
                if (!d.hasUpdate) {
                    return;
                }
            }
        }
        applyCandidateEvent(app::CandidateEvent::Resume);
    }
}

bool OrderFlowImpl::chechFace()
{
    const CandidateDateInfo dInfo = candidateContext.value<CandidateDateInfo>(_("candidateDate"));
    if (dInfo.train.isEmpty() || dInfo.train[0].seatType.isEmpty()) {
        return false;
    }
    QUrl url(_(CHECHFACE));
    ReqParam param;
    QString secretList;
    QString tmp;

    // secretStr#席别代码|
    if (!dInfo.train.isEmpty() && !dInfo.train[0].seatType.isEmpty()) {
        tmp.append(dInfo.train[0].secretStr);
        tmp.append('#');
        tmp.append(dInfo.train[0].seatType[0]);
        tmp.append('|');
        secretList.append(tmp.toUtf8().toPercentEncoding());
        tmp.clear();

        SessionData *sd = &this->sessionData;
        sd->candidateInfo.diffDateTrain.append(dInfo);
        sd->candidateInfo.submitSecretStr = secretList;
        sd->setRunStatus(ESUBMITCANDIDATE);
        param.put(_("secretList"), secretList);
        param.put(_("_json_att"), _(""));
        qDebug() << param.get();
        QList<std::pair<QString, QString>> headers;
        headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
        headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
        owner.post(url, param, [this](QNetworkReply *reply) { checkFaceReply(reply); }, headers);
        owner.netStatInc(NetHelper::ECANDIDATE);
    }
    return true;
}

void OrderFlowImpl::checkFaceReply(QNetworkReply *reply)
{
    applyCandidateEvent(processCheckFaceReply(reply));
}

app::CandidateEvent OrderFlowImpl::processCheckFaceReply(QNetworkReply *reply)
{
    if (!isCandidateFlow(CandidateFlowCheckingFace)) {
        return app::CandidateEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    //qDebug() << varMap;

    bool status = varMap[_("status")].toBool();
    if (!status) {
        QStringList messages = varMap[_("messages")].toStringList();
        QString m = messages.isEmpty() ? _("status is false") : messages[0];
        owner.logMessage(_("候补下单时遇到错误: ") + m);
        //qDebug() << m;
        SessionData *sd = &this->sessionData;
        if (m.startsWith(_("目前您已有待支付的候补订单"))) {
            if (configData.candidateSetting.onlyCandidate) {
                return app::CandidateEvent::ExistingOrder;
            } else {
                configData.candidateSetting.isCandidate = false;
                owner.candidateDialogCloseRequested();
                sd->setRunStatus(EGRABTICKET);
                sd->candidateRunStatus = EIDLE;
                return app::CandidateEvent::Failed;
            }
        }
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    QVariantMap data = varMap[_("data")].toMap();
    bool login_flag = data[_("login_flag")].toBool();
    if (login_flag) {
        bool face_flag = data[_("face_flag")].toBool();
        QString face_check_code = data[_("face_check_code")].toString();
        if (face_flag == false) {
            bool is_show_qrcode = data[_("is_show_qrcode")].toBool();
            showCandidateWarn(face_check_code, is_show_qrcode);
            cleanupCandidateFailure();
            owner.logMessage(_("候补下单时遇到错误: 人证核验未通过"));
            QStringList messages = varMap[_("messages")].toStringList();
            qDebug() << messages;
            return app::CandidateEvent::Failed;
        } else {
            return app::CandidateEvent::Succeeded;
        }
    } else {
        cleanupCandidateFailure();
        qDebug() << "login flag is false";
        owner.logMessage(_("候补下单时遇到错误: 用户未登陆"));
        owner.grabToggleRequested();
        owner.getLoginConf();
        QStringList messages = varMap[_("messages")].toStringList();
        qDebug() << messages;
        return app::CandidateEvent::Failed;
    }
    return app::CandidateEvent::None;
}

bool OrderFlowImpl::submitCandidateOrderRequest()
{
    QUrl url(_(SUBMITCANDIDATEORDERQUEST));
    ReqParam param;

    param.put(_("secretList"), sessionData.candidateInfo.submitSecretStr);
    param.put(_("_json_att"), _(""));
    owner.post(url, param, [this](QNetworkReply *reply) { submitCandidateOrderRequestReply(reply); });
    return true;
}

void OrderFlowImpl::submitCandidateOrderRequestReply(QNetworkReply *reply)
{
    applyCandidateEvent(processSubmitCandidateOrderRequestReply(reply));
}

app::CandidateEvent OrderFlowImpl::processSubmitCandidateOrderRequestReply(QNetworkReply *reply)
{
    if (!isCandidateFlow(CandidateFlowSubmitting)) {
        return app::CandidateEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    //qDebug() << varMap;

    QVariantMap data = varMap[_("data")].toMap();
    bool flag = data[_("flag")].toBool();
    if (flag) {
        return app::CandidateEvent::Succeeded;
    } else {
        QString face_check_code = data[_("face_check_code")].toString();
        bool is_show_qrcode = data[_("is_show_qrcode")].toBool();
        showCandidateWarn(face_check_code, is_show_qrcode);
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
}

bool OrderFlowImpl::passengerInitApi()
{
    QUrl url(_(PASSENGERINITAPI));
    ReqParam param;

    owner.post(url, param, [this](QNetworkReply *reply) { passengerInitApiReply(reply); });
    return true;
}

void OrderFlowImpl::passengerInitApiReply(QNetworkReply *reply)
{
    applyCandidateEvent(processPassengerInitApiReply(reply));
}

app::CandidateEvent OrderFlowImpl::processPassengerInitApiReply(QNetworkReply *reply)
{
    if (!isCandidateFlow(CandidateFlowInitializingPassengers)) {
        return app::CandidateEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    //qDebug() << varMap;

    QVariantMap data = varMap[_("data")].toMap();
    QList<QVariant> jzdhDiffSelect = data[_("jzdhDiffSelect")].toList();
    int endTime;
    if (jzdhDiffSelect.isEmpty()) {
        owner.logMessage(_("服务器没有返回候补截止时间！"));
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    int endCandidateMinutes = configData.candidateSetting.selectedEndCandidateMinutes;
    QVector<int> t(jzdhDiffSelect.size(), 0);
    QVector<QString> m;
    QString disp = _("可选的候补截止时间为：");
    QString dispTime;
    QString tmp;
    int i;
    for (i = 0; i < jzdhDiffSelect.size(); i++) {
        endTime = jzdhDiffSelect[i].toInt();
        if (endTime >= 1440) {
            tmp = _("%1天,").arg(endTime / 1440);
            dispTime.append(tmp);
            m.append(tmp);
        } else if (endTime >= 60) {
            tmp = _("%1小时,").arg(endTime / 60);
            dispTime.append(tmp);
            m.append(tmp);
        } else {
            tmp = _("%1分钟,").arg(endTime);
            dispTime.append(tmp);
            m.append(tmp);
        }
        t[i] = qAbs(endTime - endCandidateMinutes);
    }
    if (!dispTime.isEmpty()) {
        dispTime.truncate(dispTime.length() - 1);
        owner.logMessage(disp + dispTime);
    }
    int min = INT_MAX;
    int s = -1;
    for (i = 0; i < t.size(); i++) {
        if (t[i] < min) {
            min = t[i];
            s = i;
        }
    }
    if (s != -1) {
        m[s].truncate(m[s].length() - 1);
        owner.logMessage(_("已选择最接近的可用候补截止时间: %1").arg(m[s]));
        configData.candidateSetting.selectedEndCandidateMinutes =
            jzdhDiffSelect[s].toInt();
        return app::CandidateEvent::Succeeded;
    } else {
        owner.logMessage(_("无可选截止时间，候补流程提前结束！"));
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
}

bool OrderFlowImpl::getCandidateQueueNum()
{
    QUrl url(_(CANDIDATEGETQUEUECOUNT));
    ReqParam param;

    owner.post(url, param, [this](QNetworkReply *reply) { getCandidateQueueNumReply(reply); });
    return true;
}

void OrderFlowImpl::getCandidateQueueNumReply(QNetworkReply *reply)
{
    applyCandidateEvent(processGetCandidateQueueNumReply(reply));
}

app::CandidateEvent OrderFlowImpl::processGetCandidateQueueNumReply(QNetworkReply *reply)
{
    if (!isCandidateFlow(CandidateFlowCheckingQueue)) {
        return app::CandidateEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    //qDebug() << varMap;

    QVariantMap data = varMap[_("data")].toMap();
    QVariantList queueNum = data[_("queueNum")].toList();
    if (!queueNum.isEmpty()) {
        QVariantMap d = queueNum[0].toMap();
        QString queue_info = d[_("queue_info")].toString();
        if (!queue_info.isEmpty()) {
            QString seat_type_code = d[_("seat_type_code")].toString();
            QString train_code = d[_("station_train_code")].toString();
            QString train_date = d[_("train_date")].toString();
            owner.logMessage(_("车次：%1, 乘车日期：%2, 席别：%3 %4")
                                .arg(train_code, train_date,
                                     seatTypeCodeToName(seat_type_code[0].toLatin1()),
                                     queue_info));
        }
    }
    // 额外的候补日期
    SessionData *sd = &this->sessionData;
    QString extraDate;
    QString extraDate2;
    bool hasExtraDate = false;
    QString curDate = configData.getUserConfig().tourDate;
    if (configData.candidateSetting.extraCandidateDateEn) {
        if (configData.candidateSetting.extraCandidateDate != curDate) {
            extraDate = configData.candidateSetting.extraCandidateDate;
            hasExtraDate = true;
        }
    }
    if (configData.candidateSetting.extraCandidateDate2En) {
        if (configData.candidateSetting.extraCandidateDate2 != curDate &&
            configData.candidateSetting.extraCandidateDate2 != configData.candidateSetting.extraCandidateDate) {
            extraDate2 = configData.candidateSetting.extraCandidateDate2;
            hasExtraDate = true;
        }
    }
    if (!hasExtraDate) {
        return app::CandidateEvent::Succeeded;
    } else {
        pendingCandidateDates.clear();
        struct CandidateDateInfo dInfo;
        dInfo.hasUpdate = false;
        if (!extraDate.isEmpty()) {
            dInfo.date = extraDate;
            sd->candidateInfo.diffDateTrain.append(dInfo);
            pendingCandidateDates.append(extraDate);
        }
        if (!extraDate2.isEmpty()) {
            dInfo.date = extraDate2;
            sd->candidateInfo.diffDateTrain.append(dInfo);
            pendingCandidateDates.append(extraDate2);
        }
        return app::CandidateEvent::DiffDateRequired;
    }
}

bool OrderFlowImpl::startCandidateDiffDateQueries()
{
    for (const QString &date : pendingCandidateDates) {
        queryDiffDateTicket(date);
    }
    pendingCandidateDates.clear();
    sessionData.candidateRunStatus = EWAITDIFFDATEDATA;
    return true;
}

QString OrderFlowImpl::generateCandidateTicketInfo()
{
    const QStringList &selectedPassengerList = grabSelection.passengerNames;
    int i, k;
    SessionData *sd = &this->sessionData;
    QString secretList;
    QString tmp, passType;

    sd->candidateInfo.passengers.clear();
    for (i = 0; i < selectedPassengerList.size(); i++) {
        // 票类型#姓名#证件类型#证件号#EncStr#0;
        for (k = 0; k < sd->passenger.size(); k++) {
            if (sd->passenger[k].passName == selectedPassengerList[i]) {
                break;
            }
        }
        if (k < sd->passenger.size()) {
            passType = configData.grabSetting.isStudent ? sd->passenger[k].passType :
                           sd->passenger[k].passType == _("3") ? PASSENGERADULT : sd->passenger[k].passType;
            tmp.append(passType + '#');
            tmp.append(sd->passenger[k].passName.toUtf8().toPercentEncoding());
            tmp.append('#');
            tmp.append(sd->passenger[k].passIdTypeCode);
            tmp.append('#');
            tmp.append(sd->passenger[k].passIdNo);
            tmp.append('#');
            tmp.append(sd->passenger[k].allEncStr);
            tmp.append(_("#0;"));
        } else {
            continue;
        }
        secretList.append(tmp.toUtf8().toPercentEncoding());
        tmp.clear();
        sd->candidateInfo.passengers.append(sd->passenger[k].passName);
    }
    return secretList;
}

bool OrderFlowImpl::confirmHB()
{
    QUrl url(_(CONFIRMHB));
    ReqParam param;
    SessionData *sd = &this->sessionData;

    param.put(_("passengerInfo"), generateCandidateTicketInfo());
    param.put(_("jzParam"), _(""));
    param.put(_("hbTrain"), _(""));
    param.put(_("lkParam"), _(""));
    param.put(_("sessionId"), _(""));
    param.put(_("sig"), _(""));
    param.put(_("scene"), _("nc_login"));
    param.put(_("encryptedData"), _(""));
    param.put(_("if_receive_wseat"), configData.candidateSetting.acceptNoSeat ? _("Y") : _("N"));
    param.put(_("realize_limit_time_diff"), QString::number(configData.candidateSetting.
                                                            selectedEndCandidateMinutes));
    int i, j, k;
    int count = 0;
    QString plans;
    QString seatType;
    QString acceptTrainDate;
    QString acceptTrainTime;
    QVector<QString> v;

    QString dispDate;
    QString dispTrain;
    QString dispSeat;
    QSet<QChar> seatCode;
    int totalTrain = 0;
    int totalSeat = 0;
    for (i = 0; i < sd->candidateInfo.diffDateTrain.size(); i++) {
        struct CandidateDateInfo &trainDate = sd->candidateInfo.diffDateTrain[i];
        dispDate += trainDate.date + ',';
    }
    if (!dispDate.isEmpty()) {
        dispDate.truncate(dispDate.size() - 1);
    }
    if (!sd->candidateInfo.diffDateTrain.isEmpty()) {
        struct CandidateDateInfo &trainDate = sd->candidateInfo.diffDateTrain[0];
        for (j = 0; j < trainDate.train.size(); j++) {
            if (j < 5) {
                dispTrain += trainDate.train[j].trainCode + ',';
            } else {
                break;
            }
        }
        totalTrain = trainDate.train.size() < 60 ? trainDate.train.size() : 60;
        if (!dispTrain.isEmpty()) {
            dispTrain.truncate(dispTrain.size() - 1);
        }
        if (!trainDate.train.isEmpty()) {
            for (k = 0; k < trainDate.train[0].seatType.size(); k++) {
                if (k < 3) {
                    dispSeat += seatTypeCodeToName(trainDate.train[0].seatType[k]) + ',';
                }
                if (!seatCode.contains(trainDate.train[0].seatType[k])) {
                    seatCode.insert(trainDate.train[0].seatType[k]);
                }
            }
            totalSeat = seatCode.size();
            if (!dispSeat.isEmpty()) {
                dispSeat.truncate(dispSeat.size() - 1);
            }
        }
    }
    owner.logMessage(_("正在确认候补日期%1的%2共%3趟车次, %4共%5个席别").arg(dispDate, dispTrain)
                        .arg(totalTrain)
                        .arg(dispSeat)
                        .arg(totalSeat));

    for (i = 0; i < sd->candidateInfo.diffDateTrain.size(); i++) {
        struct CandidateDateInfo &trainDate = sd->candidateInfo.diffDateTrain[i];
        for (j = 0; j < trainDate.train.size(); j++) {
            for (k = 0; k < trainDate.train[j].seatType.size(); k++) {
                // 第0个是前面已经提交过的
                if (i == 0 && j == 0 && k == 0)
                    continue;

                // secretStr,seatTypeCode#
                if (count < 60) {
                    plans.append(trainDate.train[j].secretStr);
                    plans.append(',');
                    plans.append(trainDate.train[j].seatType[k]);
                    plans.append('#');
                }
                count++;
            }
        }
        if (j) {
            QString date = trainDate.date;
            v.append(date.remove('-'));
        }
    }

    if (!sd->candidateInfo.diffDateTrain.isEmpty() &&
        !sd->candidateInfo.diffDateTrain[0].train.isEmpty()) {
        seatType.append(sd->candidateInfo.diffDateTrain[0].train[0].seatType);
    }
    if (configData.candidateSetting.acceptNewTrain) {
        std::sort(v.begin(), v.end());
        for (auto &d : v) {
            acceptTrainDate.append(_("%1#").arg(d));
            acceptTrainTime.append(_("%1%2#").arg(configData.candidateSetting.extraCandidateStartHour, 2, 10, QChar('0'))
                                             .arg(configData.candidateSetting.extraCandidateEndHour, 2, 10, QChar('0')));
        }
    }
    // 备选日期的列车
    param.put(_("plans"), plans.toUtf8().toPercentEncoding());
    // 增开列车
    param.put(_("tmp_train_date"), acceptTrainDate.toUtf8().toPercentEncoding());
    param.put(_("tmp_train_time"), acceptTrainTime.toUtf8().toPercentEncoding());
    param.put(_("add_train_flag"), configData.candidateSetting.acceptNewTrain && !v.isEmpty() ? "Y" : _("N"));
    // 增开列车座位
    param.put(_("add_train_seat_type_code"), seatType);
    qDebug() << param.get();
    owner.post(url, param, [this](QNetworkReply *reply) { confirmHBReply(reply); });
    return true;
}

void OrderFlowImpl::confirmHBReply(QNetworkReply *reply)
{
    applyCandidateEvent(processConfirmHBReply(reply));
}

app::CandidateEvent OrderFlowImpl::processConfirmHBReply(QNetworkReply *reply)
{
    if (!isCandidateFlow(CandidateFlowConfirming)) {
        return app::CandidateEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    qDebug() << __FUNCTION__;
    //qDebug() << varMap;

    bool status = varMap[_("status")].toBool();
    if (!status) {
        QStringList messages = varMap[_("messages")].toStringList();
        if (!messages.isEmpty()) {
            owner.logMessage(messages[0]);
        }
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    QVariantMap data = varMap[_("data")].toMap();
    if (data.isEmpty()) {
        owner.logMessage(_("系统忙，请稍后再试！"));
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    QString msg = data[_("msg")].toString();
    if (!msg.isEmpty()) {
        owner.logMessage(msg);
    }
    bool isAsync = data[_("isAsync")].toBool();
    bool flag = data[_("flag")].toBool();
    if (isAsync) {
        if (flag) {
            return app::CandidateEvent::Succeeded;
        } else {
            if (!msg.isEmpty()) {
                owner.logMessage(msg);
            }
            cleanupCandidateFailure();
            return app::CandidateEvent::Failed;
        }
    } else {
        if (flag) {
            if (!msg.isEmpty()) {
                owner.logMessage(msg);
            } else {
                owner.logMessage(_("系统错误"));
            }
        }
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    return app::CandidateEvent::None;
}

bool OrderFlowImpl::requestCandidateQueue()
{
    QUrl url(_(CANDIDATEQUERYQUEUE));
    ReqParam param;

    owner.post(url, param, [this](QNetworkReply *reply) { candidateQueryQueueReply(reply); });
    return true;
}

void OrderFlowImpl::candidateQueryQueueReply(QNetworkReply *reply)
{
    applyCandidateEvent(processCandidateQueryQueueReply(reply));
}

app::CandidateEvent OrderFlowImpl::processCandidateQueryQueueReply(QNetworkReply *reply)
{
    if (!isCandidateFlow(CandidateFlowWaitingQueue)) {
        return app::CandidateEvent::None;
    }
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    qDebug() << __FUNCTION__;
    //qDebug() << varMap;

    QVariantMap data = varMap[_("data")].toMap();
    if (data.isEmpty()) {
        owner.logMessage(_("系统忙，请稍后再试！"));
        cleanupCandidateFailure();
        return app::CandidateEvent::Failed;
    }
    int status = data[_("status")].toInt();
    QString msg = data[_("msg")].toString();
    if (!msg.isEmpty()) {
        owner.logMessage(msg);
    }
    bool isAsync = data[_("isAsync")].toBool();
    bool flag = data[_("flag")].toBool();
    app::CandidateEvent event = app::CandidateEvent::None;
    if (isAsync) {
        if (flag) {
            if (status == 1) {
                // htmlHref.lineUpPayConfirm
                if (queryCandidateTimer) {
                    queryCandidateTimer->stop();
                }
                QString reserve_no = data[_("reserve_no")].toString();
                if (!prepareCandidateSuccess(reserve_no)) {
                    return app::CandidateEvent::Failed;
                }
                event = app::CandidateEvent::Completed;
            } else if (status == -1) {
                owner.logMessage(!msg.isEmpty() ? msg : _("排队失败！"));
                cleanupCandidateFailure();
                if (queryCandidateTimer) {
                    queryCandidateTimer->stop();
                }
                return app::CandidateEvent::Failed;
            } else {
                int waitTime = data[_("waitTime")].toInt();
                int mins = waitTime / 60;
                int secs = waitTime % 60;
                owner.logMessage(_("12306系统正在处理中，预计等待时间%1").arg(mins > 0 ?
                                                       _("%1分%2秒").arg(mins).arg(secs) :
                                                       _("%1秒").arg(secs)));
                if (!queryCandidateTimer) {
                    queryCandidateTimer = new QTimer;
                    QObject::connect(queryCandidateTimer, &QTimer::timeout, &owner, [=] {
                        applyCandidateEvent(app::CandidateEvent::Retry);
                    });
                }
                queryCandidateTimer->setInterval(mins > 0 ? 10000 : 1000);
                queryCandidateTimer->start();
            }
        } else {
            owner.logMessage(!msg.isEmpty() ? msg : _("系统错误"));
            cleanupCandidateFailure();
            if (queryCandidateTimer) {
                queryCandidateTimer->stop();
            }
            return app::CandidateEvent::Failed;
        }
    } else {
        if (flag) {
            // htmlHref.lineUpPayConfirm
            QString reserve_no = data[_("reserve_no")].toString();
            if (!prepareCandidateSuccess(reserve_no)) {
                return app::CandidateEvent::Failed;
            }
            event = app::CandidateEvent::Completed;
        } else {
            owner.logMessage(!msg.isEmpty() ? msg : _("系统错误"));
            cleanupCandidateFailure();
            if (queryCandidateTimer) {
                queryCandidateTimer->stop();
            }
            return app::CandidateEvent::Failed;
        }
        if (queryCandidateTimer) {
            queryCandidateTimer->stop();
        }
    }
    return event;
}

void OrderFlowImpl::sendMail()
{
    SessionData *sd = &this->sessionData;
    if (configData.notifySetting.emailNotify.notifyEmailEnable) {
        QString mailTemplate = "<html>"
                               "<head>"
                               "<meta charset=\"UTF-8\">"
                               "</head>"
                               "<body>"
                               "<p>恭喜您预订的车次%1已经出票成功，请您及时支付，否则订单超时将自动取消，订单详情如下：</p>"
                               "<br />"
                               "<table border=\"1\" style=\"color: #8B1A1A; background-color: #FFFAFA; margin-left: 20px\">"
                               "<tr>"
                               "<td>乘客</td><td>下单时间</td><td>乘车日期</td><td>车次</td><td>席别</td><td>始发站</td><td>终点站</td>"
                               "<td>出发站</td><td>到达站</td><td>出发时间</td><td>到达时间</td><td>历时</td>"
                               "</tr>";
        QString mailContent;
        QDateTime now = QDateTime::currentDateTime();
        mailContent += mailTemplate.arg(sd->submitTicketInfo.trainCode);
        for (int i = 0; i < sd->submitTicketInfo.submitSeatType.size(); i++) {
            mailContent += _("<tr>");
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.submitSeatType[i].first);
            mailContent += _("<td>%1</td>").arg(now.toString(_("yyyy-MM-dd hh:mm:ss")));
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.date);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.trainCode);
            mailContent += _("<td>%1</td>").arg(seatTypeCodeToName(sd->submitTicketInfo.submitSeatType[i].second));
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.startSTationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.endStationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.fromStationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.toStationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.fromTime);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.toTime);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.travelTime);
            mailContent += _("</tr>");
        }
        mailContent += "</table>"
            "<p>您收到此通知是因为您在<a href=\"https://www.op9.top\">云映程序</a>配置了此邮箱，"
            "如您未使用<a href=\"https://www.op9.top\">云映程序</a>进行过相关配置或未授权他人使用此邮箱，请忽略本邮件。</p>"
            "</body>"
            "</html>";
        owner.mailRequested(mailContent);
    }
}

void OrderFlowImpl::sendCandidateMail()
{
    SessionData *sd = &this->sessionData;
    if (configData.notifySetting.emailNotify.notifyEmailEnable) {
        QString mailTemplate = "<html>"
                               "<head>"
                               "<meta charset=\"UTF-8\">"
                               "</head>"
                               "<body>"
                               "<p>恭喜您候补车票已经出票成功，请您及时支付，否则订单超时将自动取消，订单详情如下：</p>"
                               "<br />"
                               "<table border=\"1\" style=\"color: #8B1A1A; background-color: #FFFAFA; margin-left: 20px\">"
                               "<tr>"
                               "<td>乘客</td><td>下单时间</td><td>乘车日期</td><td>车次</td><td>席别</td>"
                               "</tr>";
        QString mailContent;
        QDateTime now = QDateTime::currentDateTime();
        mailContent += mailTemplate;
        QString text;
        for (int i = 0; i < sd->candidateInfo.passengers.size(); i++) {
            mailContent += _("<tr>");
            mailContent += _("<td>%1</td>").arg(sd->candidateInfo.passengers[i]);
            mailContent += _("<td>%1</td>").arg(now.toString(_("yyyy-MM-dd hh:mm:ss")));
            mailContent += _("<td>");

            for (auto &trainDate : sd->candidateInfo.diffDateTrain) {
                text += trainDate.date + ("、");
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("</td>");
            text.clear();
            for (auto &trainAtDate : sd->candidateInfo.diffDateTrain) {
                for (auto &train : trainAtDate.train) {
                    if (!text.contains(train.trainCode))
                        text += train.trainCode + _("、");
                }
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("<td>%1</td>").arg(text);
            text.clear();
            for (auto &seatType : sd->candidateInfo.allSeatType) {
                text += seatTypeCodeToName(seatType) + _("、");
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("<td>%1</td>").arg(text);
            mailContent += _("</tr>");
            text.clear();
        }
        mailContent += "</table>"
                       "<p>您收到此通知是因为您在<a href=\"https://www.op9.top\">云映程序</a>配置了此邮箱，"
                       "如您未使用<a href=\"https://www.op9.top\">云映程序</a>进行过相关配置或未授权他人使用此邮箱，请忽略本邮件。</p>"
                       "</body>"
                       "</html>";
        owner.mailRequested(mailContent);
    }
}

bool OrderFlowImpl::prepareCandidateSuccess(const QString &reserve_no)
{
    // 成功信息先放进上下文，等 Completed 事件落到 Succeeded 时由边上的动作取用。
    if (reserve_no.isEmpty()) {
        return false;
    }
    candidateContext.setValue(_("reserve_no"), reserve_no);
    return true;
}

bool OrderFlowImpl::completeExistingCandidateSuccess()
{
    sessionData.lastRunSuccess = true;
    owner.grabToggleRequested();
    return true;
}

bool OrderFlowImpl::completeCandidateSuccess()
{
    const QString reserve_no = candidateContext.value<QString>(_("reserve_no"));
    SessionData *sd = &this->sessionData;
    sd->candidateRunStatus = ESUBMITCANDIDATESUCCESS;
    QString msg;
    if (configData.paySetting.activePay) {
        msg = _("候补订单提交成功，候补订单号：%1").arg(reserve_no);
    } else {
        msg = _("候补订单提交成功，候补订单号：%1，为避免订单超时取消，请您尽快完成支付").arg(reserve_no);
    }

    owner.logMessage(msg);
    // htmlHref.lineUpPayConfirm
    // 结束任务
    sendCandidateMail();
    sd->candidateInfo.diffDateTrain.clear();
    sd->candidateInfo.submitSecretStr.clear();
    sd->candidateInfo.allSeatType.clear();
    owner.wxNotifyRequested(msg);

    if (configData.candidateSetting.onlyCandidate) {
        sd->lastRunSuccess = true;
        owner.grabToggleRequested();
        if (configData.generalSetting.playMusic) {
            owner.musicToggleRequested();
        }
    } else {
        configData.candidateSetting.isCandidate = false;
        owner.candidateDialogCloseRequested();
        sd->setRunStatus(EGRABTICKET);
        sd->candidateRunStatus = EIDLE;
    }
    // 支付
    if (configData.paySetting.activePay) {
        owner.getMyPublicIp();
        owner.cpayOrderInit();
    } else {
        owner.resetRefererUrl();
    }
    return true;
}
