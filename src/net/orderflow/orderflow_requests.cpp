#include "net/orderflow/orderflowimpl.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/domain/submit_draft.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "12306.h"
#include "core/analysis/analysis.h"
#include "core/protocol/traininfoparser.h"
#include "core/net/request_params.h"

#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QTimer>

#include <algorithm>
#include <climits>
#include "net/queryprotocolstate.h"
#include "net/httptransport.h"

using namespace core::orderflow;

void OrderFlowImpl::queryDiffDateTicket(const QString &date)
{
    QUrl url;
    // 拷贝一份：快照对象在离开作用域后就没人持有了，配置值要随请求一起存活。
    const UserConfig uc = config()->getUserConfig();
    QString args;

    args = _("?leftTicketDTO.train_date=%1"
                "&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
                .arg(date, uc.staFromCode, uc.staToCode);
    url.setUrl(m_state.leftTicketUrl + args);

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    http().get2(url, [this, date](QNetworkReply *reply) { queryDiffDateTicketReply(reply, date); }, headers);
}

bool OrderFlowImpl::requestCheckUser()
{
    QUrl url(QStringLiteral(LOGINCHECKUSER));
    ReqParam param;
    param.put(_("_json_att"), QLatin1String(""));

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    http().post(url, param, orderReply([this](QNetworkReply *reply) { checkUserReply(reply); }), headers);
    logMessage(_("正在校验登陆状态..."));
    qDebug() << __FUNCTION__;
    return true;
}

bool OrderFlowImpl::initDc()
{
    QUrl url = QStringLiteral(INITDC);
    ReqParam param;
    http().post(url, param, orderReply([this](QNetworkReply *reply) { initDcReply(reply); }));
    qDebug() << __FUNCTION__;
    return true;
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
    param.put(_("bed_level_info"), core::Encoded(sd->submitTicketInfo.bedLevelInfo));
    param.put(_("seat_discount_info"), core::Encoded(sd->submitTicketInfo.seatDiscountInfo));
    param.put(_("undefined"), QLatin1String(""));

    //sessionData.submitTicketInfo.repeatSubmitToken = QLatin1String("");

    http().post(url, param, orderReply([this](QNetworkReply *reply) { submitOrderRequestReply(reply); }));
    logMessage(_("正在提交订单..."));
    qDebug() << __FUNCTION__;
    netStatInc(ESUBMIT);
    return true;
}

bool OrderFlowImpl::checkOrderInfo()
{
    QUrl url(QStringLiteral(CHECKORDERINFO));
    ReqParam param;
    SessionData *sd = &this->sessionData;
    param.put(_("cancel_flag"), _("2"));
    param.put(_("bed_level_order_num"), _("000000000000000000000000000000"));
    param.put(_("passengerTicketStr"), core::Encoded(sd->submitTicketInfo.passengerTicketInfo));
    param.put(_("oldPassengerStr"), core::Encoded(sd->submitTicketInfo.oldPassengerTicketInfo));
    param.put(_("tour_flag"), _("dc"));
    param.put(_("whatsSelect"), sd->whatsSelect(true, config()->grabSetting) ? "1" : "0");
    param.put(_("sessionId"), QLatin1String(""));
    param.put(_("sig"), QLatin1String(""));
    param.put(_("scene"), _("nc_login"));
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    http().post(url, param, orderReply([this](QNetworkReply *reply) { checkOrderInfoReply(reply); }));
    logMessage(_("正在校验订单..."));

    qDebug() << __FUNCTION__;
    return true;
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
                                 sd->submitTicketInfo.submitSeatType[0].second : QString(""));
    param.put(_("fromStationTelecode"), sd->submitTicketInfo.fromStationCode);
    param.put(_("toStationTelecode"), sd->submitTicketInfo.toStationCode);
    // 网页这边交给浏览器编码一次，服务端解出来是原始 ypInfoDetail；客户端裸拼接不编码，
    // 于是必须自己补这一次百分号编码，否则服务端拿到的是未解码的 %3D 字面量。
    param.put(_("leftTicket"), core::Encoded(sd->submitTicketInfo.ypDetailInfo.toUtf8().toPercentEncoding()));
    param.put(_("purpose_codes"), sd->submitTicketInfo.purposeCodes);
    param.put(_("train_location"), sd->submitTicketInfo.trainLocation);
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    http().post(url, param, orderReply([this](QNetworkReply *reply) { getQueueCountReply(reply); }));
    logMessage(_("正在获取实时余票及排队信息..."));
    qDebug() << __FUNCTION__;
    return true;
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
                logMessage(_("提交选座%1，实际座位号以系统出票结果为准").arg(selectedSeats));
            } else {
                if (selectedSeats.size() < sd->submitTicketInfo.submitSeatType.size() * 2) {
                    if (selectedSeats.isEmpty()) {
                        logMessage(_("本次席别未选座，将由系统随机分配座位"));
                    } else {
                        logMessage(_("已选座人数少于提交人数，本次提交不选座，将由系统随机分配座位"));
                        selectedSeats.clear();
                    }
                } else {
                    logMessage(_("提交选座%1，实际座位号以系统出票结果为准").arg(selectedSeats));
                }
            }
        } else {
            logMessage(_("本次提交暂不支持选座，如已选座，将忽略"));
        }
    } else {
        logMessage(_("本次列车暂不支持选座，如已选座，将忽略"));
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
            logMessage(_("已选铺人数少于提交人数，本次提交不选铺，将由系统随机分配卧铺"));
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
            logMessage(msg);
        } else {
            bedStr = _("000");
            logMessage(_("本次席别未选铺，将由系统随机分配卧铺"));
        }
    } else {
        bedStr = _("000");
    }

    return bedStr;
}

bool OrderFlowImpl::confirmSingle()
{
    QUrl url(QStringLiteral(CONFIRMSINGLE));
    ReqParam param;
    SessionData *sd = &this->sessionData;

    param.put(_("passengerTicketStr"), core::Encoded(sd->submitTicketInfo.passengerTicketInfo));
    param.put(_("oldPassengerStr"), core::Encoded(sd->submitTicketInfo.oldPassengerTicketInfo));
    // 网页这个字段始终存在，没有图形验证码时就是空串；缺字段与空值在服务端不是一回事。
    param.put(_("randCode"), QLatin1String(""));
    param.put(_("purpose_codes"), sd->submitTicketInfo.purposeCodes);
    param.put(_("key_check_isChange"), sd->submitTicketInfo.keyCheckIsChange);
    param.put(_("leftTicketStr"), core::Encoded(sd->submitTicketInfo.leftTicketStr.toUtf8().toPercentEncoding()));
    param.put(_("train_location"), sd->submitTicketInfo.trainLocation);
    param.put(_("choose_seats"), getCommitSeatStr());
    param.put(_("seatDetailType"), getCommitBedStr());
    param.put(_("is_jy"), _("N"));
    param.put(_("is_cj"), _("N"));
    param.put(_("whatsSelect"), sd->whatsSelect(true, config()->grabSetting) ? _("1") : _("0"));
    param.put(_("roomType"), _("00"));
    param.put(_("dwAll"), _("N"));
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    http().post(url, param, orderReply([this](QNetworkReply *reply) { confirmSingleReply(reply); }));
    logMessage(_("正在确认订单..."));
    qDebug() << __FUNCTION__;
    return true;
}

void OrderFlowImpl::prepareSubmit(const SubmitTicketDraft &draft)
{
    SubmitTicketInfo &info = sessionData.submitTicketInfo;

    info.trainCode = draft.trainCode;
    info.trainNo = draft.trainNo;
    info.secretStr = draft.secretStr;
    info.ypDetailInfo = draft.ypDetailInfo;
    info.date = draft.date;
    info.startSTationName = draft.startSTationName;
    info.endStationName = draft.endStationName;
    info.fromStationCode = draft.fromStationCode;
    info.fromStationName = draft.fromStationName;
    info.toStationCode = draft.toStationCode;
    info.toStationName = draft.toStationName;
    info.fromTime = draft.fromTime;
    info.toTime = draft.toTime;
    info.travelTime = draft.travelTime;
    info.submitSeatType = draft.submitSeatType;
    info.passengerTicketInfo = draft.passengerTicketInfo;
    info.oldPassengerTicketInfo = draft.oldPassengerTicketInfo;
    info.bedLevelInfo = draft.bedLevelInfo;
    info.seatDiscountInfo = draft.seatDiscountInfo;
}

bool OrderFlowImpl::confirmSingleForQueue()
{
    QUrl url(QStringLiteral(CONFIRMSINGLEFORQUEUE));
    ReqParam param;
    SessionData *sd = &this->sessionData;

    param.put(_("passengerTicketStr"), core::Encoded(sd->submitTicketInfo.passengerTicketInfo));
    param.put(_("oldPassengerStr"), core::Encoded(sd->submitTicketInfo.oldPassengerTicketInfo));
    // 网页这个字段始终存在，没有图形验证码时就是空串；缺字段与空值在服务端不是一回事。
    param.put(_("randCode"), QLatin1String(""));
    param.put(_("purpose_codes"), sd->submitTicketInfo.purposeCodes);
    param.put(_("key_check_isChange"), sd->submitTicketInfo.keyCheckIsChange);
    param.put(_("leftTicketStr"), core::Encoded(sd->submitTicketInfo.leftTicketStr.toUtf8().toPercentEncoding()));
    param.put(_("train_location"), sd->submitTicketInfo.trainLocation);
    param.put(_("choose_seats"), getCommitSeatStr());
    param.put(_("seatDetailType"), getCommitBedStr());
    param.put(_("is_jy"), _("N"));
    param.put(_("is_cj"), _("Y"));
    param.put(_("encryptedData"), QLatin1String(""));
    param.put(_("whatsSelect"), sd->whatsSelect(true, config()->grabSetting) ? _("1") : _("0"));
    param.put(_("roomType"), _("00"));
    param.put(_("dwAll"), _("N"));
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), sd->submitTicketInfo.repeatSubmitToken);

    http().post(url, param, orderReply([this](QNetworkReply *reply) { confirmSingleForQueueReply(reply); }));
    logMessage(_("正在确认订单..."));
    //qDebug() << param.get();
    qDebug() << __FUNCTION__;
    return true;
}

bool OrderFlowImpl::startOrderWaitingQueue()
{
    if (!queryOrderTimer) {
        queryOrderTimer = new QTimer;
        queryOrderTimer->setInterval(1000);
        QObject::connect(queryOrderTimer, &QTimer::timeout, this, [this]() { displayWaitTime(); });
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
        logMessage(_("12306系统正在处理中，请稍等..."));
        if (orderWaitTime <= 0) {
            // 等到了 0，轮询使命结束；后续由 handleWaitTimeout() 发结果查询。
            stopAndDeleteOrderTimer();
            handleWaitTimeout();
        }
    } else if (orderWaitTime <= 30 * 60) {
        logMessage(_("12306系统正在处理中，最新预估等待时间%1，请耐心等待...").arg(waitMinStr));
    } else {
        logMessage(_("12306系统正在处理中，预计等待时间超过30分钟，请耐心等待..."));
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
    http().get(url, orderReply([this](QNetworkReply *reply) { queryOderWaitTimeReply(reply); }));
    qDebug() << __FUNCTION__;
}

void OrderFlowImpl::handleWaitTimeout()
{
    if (!isOrderFlow(OrderFlowWaitingQueue)) {
        return;
    }
    SessionData *sd = &this->sessionData;

    if (orderWaitTime == -1 || orderWaitTime == -100) {
        applyOrderEvent(core::orderflow::OrderEvent::Succeeded);
    } else if (orderWaitTime == -2){
        //int errorCode = waitOrderInfo[_("errorCode")].toInt();
        QString msg = waitOrderInfo[_("msg")].toString();
        logMessage(_("订票失败! 原因：%1").arg(msg));
        if (msg.startsWith(_("对不起，由于您取消次数过多，今日将不能继续受理您的订票请求"))) {
            events().grabToggleRequested();
        }
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        applyOrderEvent(core::orderflow::OrderEvent::Failed);
    } else if (orderWaitTime == -3) {
        logMessage(_("哎呀,订票失败! 订单已撤销"));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(sd->submitTicketInfo.trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        applyOrderEvent(core::orderflow::OrderEvent::Failed);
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
    http().post(url, param, orderReply([this](QNetworkReply *reply) { resultOrderForDcQueueReply(reply); }));
    return true;
}

bool OrderFlowImpl::chechFace()
{
    const CandidateDateInfo dInfo = candidateContext.value<CandidateDateInfo>(flowkeys::kCandidateDate);
    // secretStr#席别代码|，每个 (车次, 席别) 一段；只取第一趟车会漏掉当天其它车的票。
    QString secretList;
    for (const CandidateTrainInfo &train : dInfo.train) {
        if (train.secretStr.isEmpty() || train.seatType.isEmpty()) {
            continue;
        }
        QString item = train.secretStr;
        item.append('#');
        item.append(train.seatType[0]);
        item.append('|');
        secretList.append(item.toUtf8().toPercentEncoding());
    }
    if (secretList.isEmpty()) {
        logMessage(_("没有可候补的车次席别"));
        return false;
    }
    QUrl url(_(CHECHFACE));
    ReqParam param;
    SessionData *sd = &this->sessionData;
    sd->candidateInfo.diffDateTrain.append(dInfo);
    sd->candidateInfo.submitSecretStr = secretList;
    param.put(_("secretList"), core::Encoded(secretList));
    param.put(_("_json_att"), QLatin1String(""));
    qDebug() << __FUNCTION__ << _("请求参数：") << param.keys();
    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    http().post(url, param, orderReply([this](QNetworkReply *reply) { checkFaceReply(reply); }), headers);
    netStatInc(ECANDIDATE);
    return true;
}

bool OrderFlowImpl::submitCandidateOrderRequest()
{
    QUrl url(_(SUBMITCANDIDATEORDERQUEST));
    ReqParam param;

    param.put(_("secretList"), core::Encoded(sessionData.candidateInfo.submitSecretStr));
    param.put(_("_json_att"), QLatin1String(""));
    http().post(url, param, orderReply([this](QNetworkReply *reply) { submitCandidateOrderRequestReply(reply); }));
    return true;
}

bool OrderFlowImpl::passengerInitApi()
{
    QUrl url(_(PASSENGERINITAPI));
    ReqParam param;

    http().post(url, param, orderReply([this](QNetworkReply *reply) { passengerInitApiReply(reply); }));
    return true;
}

bool OrderFlowImpl::getCandidateQueueNum()
{
    QUrl url(_(CANDIDATEGETQUEUECOUNT));
    ReqParam param;

    http().post(url, param, orderReply([this](QNetworkReply *reply) { getCandidateQueueNumReply(reply); }));
    return true;
}

bool OrderFlowImpl::startCandidateDiffDateQueries()
{
    for (const QString &date : pendingCandidateDates) {
        queryDiffDateTicket(date);
    }
    pendingCandidateDates.clear();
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
            passType = config()->grabSetting.isStudent ? sd->passenger[k].passType :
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

    param.put(_("passengerInfo"), core::Encoded(generateCandidateTicketInfo()));
    param.put(_("jzParam"), QLatin1String(""));
    param.put(_("hbTrain"), QLatin1String(""));
    param.put(_("lkParam"), QLatin1String(""));
    param.put(_("sessionId"), QLatin1String(""));
    param.put(_("sig"), QLatin1String(""));
    param.put(_("scene"), _("nc_login"));
    param.put(_("encryptedData"), QLatin1String(""));
    param.put(_("if_receive_wseat"), config()->candidateSetting.acceptNoSeat ? _("Y") : _("N"));
    param.put(_("realize_limit_time_diff"), QString::number(candidateEndMinutes()));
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
    logMessage(_("正在确认候补日期%1的%2共%3趟车次, %4共%5个席别").arg(dispDate, dispTrain)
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
    if (config()->candidateSetting.acceptNewTrain) {
        std::sort(v.begin(), v.end());
        for (auto &d : v) {
            acceptTrainDate.append(_("%1#").arg(d));
            acceptTrainTime.append(_("%1%2#").arg(config()->candidateSetting.extraCandidateStartHour, 2, 10, QChar('0'))
                                             .arg(config()->candidateSetting.extraCandidateEndHour, 2, 10, QChar('0')));
        }
    }
    // 备选日期的列车
    param.put(_("plans"), core::Encoded(plans.toUtf8().toPercentEncoding()));
    // 增开列车
    param.put(_("tmp_train_date"), core::Encoded(acceptTrainDate.toUtf8().toPercentEncoding()));
    param.put(_("tmp_train_time"), core::Encoded(acceptTrainTime.toUtf8().toPercentEncoding()));
    param.put(_("add_train_flag"), config()->candidateSetting.acceptNewTrain && !v.isEmpty() ? "Y" : _("N"));
    // 增开列车座位
    param.put(_("add_train_seat_type_code"), seatType);
    qDebug() << __FUNCTION__ << _("请求参数：") << param.keys();
    http().post(url, param, orderReply([this](QNetworkReply *reply) { confirmHBReply(reply); }));
    return true;
}

bool OrderFlowImpl::requestCandidateQueue()
{
    QUrl url(_(CANDIDATEQUERYQUEUE));
    ReqParam param;

    http().post(url, param, orderReply([this](QNetworkReply *reply) { candidateQueryQueueReply(reply); }));
    return true;
}
