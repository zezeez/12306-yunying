#include "net/orderflow/orderflowcontroller.h"

#include "core/domain/literals.h"
#include "core/domain/passenger_type.h"
#include "core/domain/query_date.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/silent_car.h"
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
    const auto cfg = config();
    const bool studentTicket = core::studentTicketEnabled(
        cfg->grabSetting.isStudent, cfg->getUserConfig().tourDate);
    param.put(_("purpose_codes"), core::queryPurposeCodes(studentTicket));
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
    auto notice = [this](const QString &msg) {
        logMessage(msg);
        emit seatSelectionNotice(msg);
    };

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
                notice(_("提交选座%1（超出乘车人数的座位已截断），实际座位号以系统出票结果为准")
                           .arg(selectedSeats));
            } else {
                if (selectedSeats.size() < orderDraft().submitSeatType.size() * 2) {
                    if (selectedSeats.isEmpty()) {
                        notice(_("本次席别未选座，将由系统随机分配座位"));
                    } else {
                        notice(_("已选座人数少于提交人数，本次提交不选座，将由系统随机分配座位"));
                        selectedSeats.clear();
                    }
                } else {
                    notice(_("提交选座%1，实际座位号以系统出票结果为准").arg(selectedSeats));
                }
            }
        } else {
            notice(_("本次提交暂不支持选座，如已选座，将忽略"));
        }
    } else {
        notice(_("本次列车暂不支持选座，如已选座，将忽略"));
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
            if (core::SeatTypeCatalog::isBerthSubmitCode(seatType.second)) {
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
        auto notice = [this](const QString &msg) {
            logMessage(msg);
            emit seatSelectionNotice(msg);
        };
        if (choosedBedNum && choosedBedNum < commitBeds) {
            notice(_("已选铺人数少于提交人数，本次提交不选铺，将由系统随机分配卧铺"));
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
            notice(msg);
        } else {
            bedStr = _("000");
            notice(_("本次席别未选铺，将由系统随机分配卧铺"));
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
    // 静音车厢席位偏好：官网 quitecar 单选组的取值（J=分配 / F=不分配 / 0=不表态）。
    // 不再写死 N——那等于永远放弃静音车厢偏好。
    param.put(_("is_jy"), core::silentCarIsJyValue(config()->grabSetting.silentCarMode));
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
    // 与 confirmSingle 同一套取值：候补提交成功后仍可能走到排队确认页，
    // 官网两条路径读的是同一个 quitecar 单选组。
    param.put(_("is_jy"), core::silentCarIsJyValue(config()->grabSetting.silentCarMode));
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
    // 回包驱动轮询：进入排队状态先发一次查询，之后的节奏完全由服务端回包里的
    // waitTime 决定（见 processQueryOrderWaitTimeReply）。不再用本地倒计时自减——
    // 旧逻辑 waitTime 初值 1、仅 >1 才递减，永远到不了 0，状态机卡在 WaitingQueue。
    // enter() 是先跑 action 后切状态，此刻状态仍是 Confirming，因此查询函数不能带
    // expect 校验；与候补流程 requestCandidateQueue() 一致，状态校验放在回包侧。
    queryOderWaitTime();
    return true;
}

void OrderFlowController::queryOderWaitTime()
{
    // 纯发送：进入 WaitingQueue 的 action 与 Retry 自环都会调用；进入时状态尚未切换，
    // 不能在此校验状态，统一由 processQueryOrderWaitTimeReply() 兜底。
    QUrl url(_(QUERYORDERWAITTIME"?random=%1&tourFlag=dc&_json_att=&REPEAT_SUBMIT_TOKEN=%2")
                 .arg(QDateTime::currentMSecsSinceEpoch()/1000)
                 .arg(m_context.submitRuntime.repeatSubmitToken));
    http().send(HttpRequest::get(url), reply([this](QNetworkReply *r) { queryOderWaitTimeReply(r); }));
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

bool OrderFlowController::logOrderResultForDcQueue()
{
    QUrl url(_(RESULTORDERFORDCQUEUE));
    ReqParam param;
    const QString orderId = currentRound().waitOrderInfo[_("orderId")].toString();
    param.put(_("orderSequence_no"), orderId);
    // 该回执的 status/submitStatus 不代表成败，失败只记日志，绝不参与终态或重试。
    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) {
        const core::ReplyResult check = http().checkReplyOk(r);
        if (!check.isOk()) {
            logMessage(_("订票结果回执查询失败（不影响已出票结果）：%1").arg(check.detail));
        }
    }));
    return true;
}
