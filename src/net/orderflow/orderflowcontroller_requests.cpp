#include "net/orderflow/orderflowcontroller.h"

#include "core/config/appconfig.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/protocol/request_params.h"
#include "net/common/endpoints.h"
#include "net/transport/httptransport.h"

#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QLocale>
#include <QUrl>

using net::http::HttpRequest;

using namespace core::orderflow;

bool OrderFlowController::requestCheckUser()
{
    QUrl url(QStringLiteral(LOGINCHECKUSER));
    ReqParam param;
    param.put(_("_json_att"), QLatin1String(""));

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    http().send(HttpRequest::post(url, param, headers), reply([this](QNetworkReply *r) { checkUserReply(r); }));
    logMessage(_("正在校验登陆状态..."));
    return true;
}

bool OrderFlowController::initDc()
{
    QUrl url = QStringLiteral(INITDC);
    ReqParam param;
    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { initDcReply(r); }));
    return true;
}

bool OrderFlowController::submitOrderRequest()
{
    QUrl url(QStringLiteral(SUBMITORDERREQUEST));
    ReqParam param;
    // 查询回包的 secretStr 已经是 percent-encoded（含 %2B/%2F/%0A）。
    // put() 的普通值路径会再编一次，把 % 变成 %25，服务端解出的就是
    // 字面量 %2B 而不是原始 base64，导致业务层拒绝（"提交失败，请重试..."）。
    // 先还原再让 put() 重新编码，与网页端 decodeURIComponent 后提交一致；
    // 若上游哪天返回未编码串，fromPercentEncoding 是 no-op，仍然正确。
    param.put(_("secretStr"), QUrl::fromPercentEncoding(orderDraft().secretStr.toUtf8()));
    param.put(_("train_date"), orderDraft().date);
    param.put(_("back_train_date"), orderDraft().date);
    param.put(_("tour_flag"), _("dc"));
    param.put(_("purpose_codes"), _("ADULT"));
    param.put(_("query_from_station_name"), orderDraft().fromStationName);
    param.put(_("query_to_station_name"), orderDraft().toStationName);
    param.put(_("bed_level_info"), core::Encoded(orderDraft().bedLevelInfo));
    param.put(_("seat_discount_info"), core::Encoded(orderDraft().seatDiscountInfo));
    param.put(_("undefined"), QLatin1String(""));

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { submitOrderRequestReply(r); }));
    logMessage(_("正在提交订单..."));
    netStatInc(ESUBMIT);
    return true;
}

bool OrderFlowController::checkOrderInfo()
{
    QUrl url(QStringLiteral(CHECKORDERINFO));
    ReqParam param;
    param.put(_("cancel_flag"), _("2"));
    param.put(_("bed_level_order_num"), _("000000000000000000000000000000"));
    param.put(_("passengerTicketStr"), core::Encoded(orderDraft().passengerTicketInfo));
    param.put(_("oldPassengerStr"), core::Encoded(orderDraft().oldPassengerTicketInfo));
    param.put(_("tour_flag"), _("dc"));
    param.put(_("whatsSelect"), orderCommand().whatsSelect() ? "1" : "0");
    param.put(_("sessionId"), QLatin1String(""));
    param.put(_("sig"), QLatin1String(""));
    param.put(_("scene"), _("nc_login"));
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), m_context.submitRuntime.repeatSubmitToken);

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { checkOrderInfoReply(r); }));
    logMessage(_("正在校验订单..."));

    return true;
}

bool OrderFlowController::getQueueCount()
{
    QUrl url(QStringLiteral(GETQUEUECOUNT));
    ReqParam param;
    // "ddd MMM dd yyyy 00:00:00 GMT+0800 (中国标准时间)" 原样交给 put() 编码一次。
    // 以前这里手工拼了 %3A / %2B / %E4%B8%AD...，put() 又把 '%' 编成 '%25'，
    // 服务端解出 %253A 字面量、日期解析失败，返回「系统忙，请稍后重试」。
    // 显式用 C locale，避免系统中文环境下 toString 输出「周日 十二月」，
    // 12306 只认英文星期/月缩写。
    const QString dateStr =
        QLocale(QLocale::C).toString(QDate::fromString(orderDraft().date, _("yyyy-MM-dd")),
                                     _("ddd MMM dd yyyy")) +
        _(" 00:00:00 GMT+0800 (中国标准时间)");
    param.put(_("train_date"), dateStr);
    param.put(_("train_no"), orderDraft().trainNo);
    param.put(_("stationTrainCode"), orderDraft().trainCode);
    param.put(_("seatType"), !orderDraft().submitSeatType.isEmpty() ?
                                 orderDraft().submitSeatType[0].second : QString(""));
    param.put(_("fromStationTelecode"), orderDraft().fromStationCode);
    param.put(_("toStationTelecode"), orderDraft().toStationCode);
    // 网页这边交给浏览器编码一次，服务端解出来是原始 ypInfoDetail；客户端裸拼接不编码，
    // 于是必须自己补这一次百分号编码，否则服务端拿到的是未解码的 %3D 字面量。
    param.put(_("leftTicket"), core::Encoded(orderDraft().ypDetailInfo.toUtf8().toPercentEncoding()));
    param.put(_("purpose_codes"), m_context.submitRuntime.purposeCodes);
    param.put(_("train_location"), m_context.submitRuntime.trainLocation);
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), m_context.submitRuntime.repeatSubmitToken);

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { getQueueCountReply(r); }));
    logMessage(_("正在获取实时余票及排队信息..."));
    return true;
}

QString OrderFlowController::getCommitSeatStr()
{
    QString selectedSeats;
    const core::orderflow::OrderRoundState &state = currentRound();

    if (state.canChooseSeats && !state.chooseSeat.isEmpty() &&
        !orderDraft().submitSeatType.isEmpty()) {
        QChar isSame = orderDraft().submitSeatType[0].second;
        int i;
        for (i = 1; i < orderDraft().submitSeatType.size(); i++) {
            if (orderDraft().submitSeatType[i].second != isSame) {
                break;
            }
        }
        if (i == orderDraft().submitSeatType.size() && state.chooseSeat.contains(isSame)) {
            // 选座来自本轮冻结的命令，不是可被下一份查询回包改写的共享选择快照。
            selectedSeats = orderCommand().seatType == isSame ? orderCommand().seats : QString();
            if (selectedSeats.size() > orderDraft().submitSeatType.size() * 2) {
                selectedSeats.truncate(orderDraft().submitSeatType.size() * 2);
                logMessage(_("提交选座%1，实际座位号以系统出票结果为准").arg(selectedSeats));
            } else {
                if (selectedSeats.size() < orderDraft().submitSeatType.size() * 2) {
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

QString OrderFlowController::getCommitBedStr()
{
    int commitBeds = 0;
    int bedPos[3];
    QString bedStr;
    QString msg;

    const core::orderflow::OrderRoundState &state = currentRound();
    if (state.canChooseBeds) {
        for (const QPair<QString, QChar> &seatType : orderDraft().submitSeatType) {
            if (seatType.second == '3' || seatType.second == '4' ||
                seatType.second == '6' || seatType.second == 'F' ||
                seatType.second == 'I' || seatType.second == 'J') {
                commitBeds++;
            }
        }
        // 选铺同样读冻结快照，查询结果再回来也改不到本轮选择。
        bedPos[0] = orderCommand().bedLow;     // 下铺
        bedPos[1] = orderCommand().bedMiddle;  // 中铺
        bedPos[2] = orderCommand().bedHigh;    // 上铺
        if (!state.isCanChooseMid) {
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

bool OrderFlowController::confirmSingle()
{
    QUrl url(QStringLiteral(CONFIRMSINGLE));
    ReqParam param;

    param.put(_("passengerTicketStr"), core::Encoded(orderDraft().passengerTicketInfo));
    param.put(_("oldPassengerStr"), core::Encoded(orderDraft().oldPassengerTicketInfo));
    // 网页这个字段始终存在，没有图形验证码时就是空串；缺字段与空值在服务端不是一回事。
    param.put(_("randCode"), QLatin1String(""));
    param.put(_("purpose_codes"), m_context.submitRuntime.purposeCodes);
    param.put(_("key_check_isChange"), m_context.submitRuntime.keyCheckIsChange);
    param.put(_("leftTicketStr"),
              core::Encoded(m_context.submitRuntime.leftTicketStr.toUtf8().toPercentEncoding()));
    param.put(_("train_location"), m_context.submitRuntime.trainLocation);
    param.put(_("choose_seats"), getCommitSeatStr());
    param.put(_("seatDetailType"), getCommitBedStr());
    param.put(_("is_jy"), _("N"));
    param.put(_("is_cj"), _("N"));
    param.put(_("whatsSelect"), orderCommand().whatsSelect() ? _("1") : _("0"));
    param.put(_("roomType"), _("00"));
    param.put(_("dwAll"), _("N"));
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), m_context.submitRuntime.repeatSubmitToken);

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { confirmSingleReply(r); }));
    logMessage(_("正在确认订单..."));
    return true;
}

bool OrderFlowController::confirmSingleForQueue()
{
    QUrl url(QStringLiteral(CONFIRMSINGLEFORQUEUE));
    ReqParam param;

    param.put(_("passengerTicketStr"), core::Encoded(orderDraft().passengerTicketInfo));
    param.put(_("oldPassengerStr"), core::Encoded(orderDraft().oldPassengerTicketInfo));
    // 网页这个字段始终存在，没有图形验证码时就是空串；缺字段与空值在服务端不是一回事。
    param.put(_("randCode"), QLatin1String(""));
    param.put(_("purpose_codes"), m_context.submitRuntime.purposeCodes);
    param.put(_("key_check_isChange"), m_context.submitRuntime.keyCheckIsChange);
    param.put(_("leftTicketStr"),
              core::Encoded(m_context.submitRuntime.leftTicketStr.toUtf8().toPercentEncoding()));
    param.put(_("train_location"), m_context.submitRuntime.trainLocation);
    param.put(_("choose_seats"), getCommitSeatStr());
    param.put(_("seatDetailType"), getCommitBedStr());
    param.put(_("is_jy"), _("N"));
    param.put(_("is_cj"), _("Y"));
    param.put(_("encryptedData"), QLatin1String(""));
    param.put(_("whatsSelect"), orderCommand().whatsSelect() ? _("1") : _("0"));
    param.put(_("roomType"), _("00"));
    param.put(_("dwAll"), _("N"));
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), m_context.submitRuntime.repeatSubmitToken);

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { confirmSingleForQueueReply(r); }));
    logMessage(_("正在确认订单..."));
    return true;
}

bool OrderFlowController::startOrderWaitingQueue()
{
    if (!m_strategy.hasPollTimer()) {
        m_strategy.startPollTimer(1000, [this]() { displayWaitTime(); });
        round().waitTime = 1;
        round().nextRequestOrderStatusTime = 1;
    }
    return true;
}

void OrderFlowController::displayWaitTime()
{
    if (!m_strategy.expect(OrderFlowWaitingQueue, "waitingQueue")) {
        return;
    }
    core::orderflow::OrderRoundState &state = round();
    if (state.waitTime == state.nextRequestOrderStatusTime) {
        queryOderWaitTime();
    }
    QString waitMinStr;
    int minute = state.waitTime / 60;
    if (minute > 1) {
        waitMinStr.append(_("%1分").arg(minute));
    } else {
        waitMinStr.append(_("1分"));
    }
    if (state.waitTime > 1)
    {
        --state.waitTime;
    }
    if (state.waitTime <= 5) {
        logMessage(_("12306系统正在处理中，请稍等..."));
        if (state.waitTime <= 0) {
            // 等到了 0，轮询使命结束；后续由 handleWaitTimeout() 发结果查询。
            m_strategy.stopPollTimer();
            handleWaitTimeout();
        }
    } else if (state.waitTime <= 30 * 60) {
        logMessage(_("12306系统正在处理中，最新预估等待时间%1，请耐心等待...").arg(waitMinStr));
    } else {
        logMessage(_("12306系统正在处理中，预计等待时间超过30分钟，请耐心等待..."));
    }
}

void OrderFlowController::queryOderWaitTime()
{
    if (!m_strategy.expect(OrderFlowWaitingQueue, "waitingQueue")) {
        return;
    }
    QUrl url(_(QUERYORDERWAITTIME"?random=%1&tourFlag=dc&_json_att=&REPEAT_SUBMIT_TOKEN=%2")
                 .arg(QDateTime::currentMSecsSinceEpoch()/1000)
                 .arg(m_context.submitRuntime.repeatSubmitToken));
    http().send(HttpRequest::get(url), reply([this](QNetworkReply *r) { queryOderWaitTimeReply(r); }));
}

void OrderFlowController::handleWaitTimeout()
{
    if (!m_strategy.expect(OrderFlowWaitingQueue, "waitingQueue")) {
        return;
    }
    const core::orderflow::OrderRoundState &state = currentRound();

    if (state.waitTime == -1 || state.waitTime == -100) {
        applyEvent(core::orderflow::OrderEvent::Succeeded);
    } else if (state.waitTime == -2) {
        //int errorCode = waitOrderInfo[_("errorCode")].toInt();
        QString msg = state.waitOrderInfo[_("msg")].toString();
        logMessage(_("订票失败! 原因：%1").arg(msg));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        recordFailure(m_context, core::FailureCategory::BusinessRejected,
                      msg.isEmpty() ? _("订票失败") : msg);
        applyEvent(core::orderflow::OrderEvent::Failed);
    } else if (state.waitTime == -3) {
        logMessage(_("哎呀,订票失败! 订单已撤销"));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        recordFailure(m_context, core::FailureCategory::BusinessRejected, _("订单已撤销"));
        applyEvent(core::orderflow::OrderEvent::Failed);
    } else {
        // Redirect to BASEURL PUBLICNAME "view/train_order.html?type=1&random=" + new Date().getTime()
    }
    return;
}

bool OrderFlowController::requestOrderResult()
{
    QUrl url(_(RESULTORDERFORDCQUEUE));
    ReqParam param;
    QString orderId = currentRound().waitOrderInfo[_("orderId")].toString();
    param.put(_("orderSequence_no"), orderId);
    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { resultOrderForDcQueueReply(r); }));
    return true;
}
