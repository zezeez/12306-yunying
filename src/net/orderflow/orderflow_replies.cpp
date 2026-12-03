#include "net/orderflow/orderflowimpl.h"
#include "net/query/queryticket.h"
#include "net/login/loginclient.h"
#include "net/contracts/ipayservice.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "core/selection/analysis.h"
#include "core/orderflow/candidate_reply.h"
#include "core/protocol/train_row_fields.h"
#include "core/protocol/traininfoparser.h"

#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QTimer>

#include <algorithm>
#include <climits>
#include "net/transport/httptransport.h"

using namespace core::orderflow;

namespace {

// 业务层的 status=false 也要带类别：登录失效、系统忙、明确业务拒绝不能混在一起。
// 只依据服务端返回的短消息判定，不把消息原文写进分类结果以外的日志。
core::ReplyResult classifyBusinessResult(const core::ReplyResult &check,
                                         const QString &message)
{
    core::ReplyResult base = check;
    base.kind = core::ReplyKind::BusinessError;
    if (message.contains(_("重新登录")) || message.contains(_("登陆状态")) ||
        message.contains(_("未登陆")) || message.contains(_("未登录"))) {
        return base.withCategory(core::FailureCategory::SessionExpired, message);
    }
    if (message.contains(_("系统忙")) || message.contains(_("稍后再试")) ||
        message.contains(_("请重试")) || message.contains(_("未查询到订单结果"))) {
        return base.withCategory(core::FailureCategory::Transient, message);
    }
    return base.withCategory(core::FailureCategory::BusinessRejected, message);
}

// 已确认的业务失败：明确指定类别，避免走默认 BusinessRejected 判断遗漏。
core::ReplyResult businessResult(const core::ReplyResult &check,
                                 core::FailureCategory category, const QString &message)
{
    core::ReplyResult base = check;
    base.kind = core::ReplyKind::BusinessError;
    return base.withCategory(category, message);
}

} // namespace

void OrderFlowImpl::queryDiffDateTicketReply(QNetworkReply *reply, const QString &date)
{
    applyCandidateEvent(processDiffDateTicketReply(reply, date));
}

core::orderflow::CandidateEvent OrderFlowImpl::processDiffDateTicketReply(QNetworkReply *reply, const QString &reqDate)
{
    if (!m_candidateStrategy.expect(CandidateFlowWaitingDiffDate, "diffDate")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCheckFace, _("候补跨日期查询"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    //qDebug() << varMap;
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    const bool status = varMap[QStringLiteral("status")].toBool();
    // 请求时带了哪个日期，这里就用哪个日期，不再从 URL 反推
    QString date = reqDate;
    bool knownDate = false;
    for (auto &d : candidateContext.candidateInfo.diffDateTrain) {
        if (d.date == reqDate) {
            d.hasUpdate = true;
            knownDate = true;
            break;
        }
    }
    if (!knownDate || date.isEmpty()) {
        return core::orderflow::CandidateEvent::Failed;
    }

    const QVariantList resultList = data[_("result")].toList();
    const core::StationCodeMap stationMap = core::stationCodeMapFromVariantMap(data[_("map")].toMap());

    // 空结果（该日期没有候补车次）是正常业务状态：记为「本日期已更新、无新增」，
    // 继续走下面的收尾逻辑，而不是把整轮候补判成失败。
    const core::orderflow::DiffDateVerdict verdict =
        core::orderflow::judgeDiffDateReply(status, !resultList.isEmpty(), !stationMap.isEmpty());
    if (verdict == core::orderflow::DiffDateVerdict::ServerFailed) {
        return core::orderflow::CandidateEvent::Failed;
    }
    if (verdict == core::orderflow::DiffDateVerdict::Malformed) {
        logMessage(_("候补查询结果缺少车站映射，无法解析"));
        return core::orderflow::CandidateEvent::Failed;
    }

    QVector<QStringList> allTrain;
    if (verdict == core::orderflow::DiffDateVerdict::HasTrains) {
        // 候补行后续要读 ECANDIDATETRAINFLAG(37) / ECANDIDATESEATLIMIT(38)，
        // 行长度下限必须由消费者需求（kTrainRowSeatFields = 39）推导，不能只按席位字段（35）放行。
        TrainInfoParseOptions parseOptions;
        parseOptions.requiredFields = core::kTrainRowSeatFields;
        parseOptions.minimumFields = core::kTrainRowSeatFields;
        parseOptions.requireSecret = true;
        parseOptions.requireTrainCode = true;
        for (const QStringList &trainInfo : TrainInfoParser::parseList(resultList, parseOptions)) {
            if (config()->candidateSetting.isCandidate) {
                allTrain.push_back(trainInfo);
            }
        }
    } else {
        logMessage(_("候补日期 %1 没有可候补车次").arg(date));
    }

    struct CandidateDateInfo dInfo;
    dInfo.date = date;
    dInfo.hasUpdate = true;
    if (verdict == core::orderflow::DiffDateVerdict::NoTrains) {
        // 空结果只表示「这一轮没查到车」，不要把上一轮该日期已经收集到的车次清掉。
        for (const auto &existing : candidateContext.candidateInfo.diffDateTrain) {
            if (existing.date == date) {
                dInfo.train = existing.train;
                break;
            }
        }
    }

    if (!allTrain.isEmpty()) {
        core::SelectionContext selection;
        selection.seatTypes = grabSelection.candidateSeatTypes;
        selection.passengers = QStringList(candidateContext.candidateInfo.passengers.cbegin(),
                                            candidateContext.candidateInfo.passengers.cend());
        const AppConfig::ConfigSnapshot cfg = config();
        selection.grabSetting = cfg->grabSetting;
        selection.candidateSetting = cfg->candidateSetting;
        selection.isTrainFrozen = [this](const QString &trainLabel) {
            return m_query.queryFrozenTrain(trainLabel);
        };
        selection.log = [this](const QString &message) { logMessage(message); };
        selection.addCandidateSeatType = [this](QChar code) {
            if (!candidateContext.candidateInfo.allSeatType.contains(code)) {
                candidateContext.candidateInfo.allSeatType.append(code);
            }
        };
        Analysis ana(allTrain, selection);
        QStringList messages;
        ana.mayCandidate(stationMap, date, grabSelection.candidateSeatTypes,
                         grabSelection.candidateTrains, messages, &dInfo);
        for (const QString &message : messages) {
            logMessage(message);
        }
    }
    bool foundDate = false;
    bool allDatesUpdated = true;
    for (auto &candidateDate : candidateContext.candidateInfo.diffDateTrain) {
        if (candidateDate.date == dInfo.date) {
            candidateDate = dInfo;
            foundDate = true;
        }
        if (!candidateDate.hasUpdate) {
            allDatesUpdated = false;
        }
    }
    if (!foundDate) {
        logMessage(_("候补日期信息不存在"));
        return core::orderflow::CandidateEvent::Failed;
    }
    return allDatesUpdated ? core::orderflow::CandidateEvent::Succeeded : core::orderflow::CandidateEvent::None;
}

void OrderFlowImpl::checkUserReply(QNetworkReply *reply)
{
    applyOrderEvent(processCheckUserReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processCheckUserReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowCheckingUser, "checkUser")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    qDebug() << __FUNCTION__;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        core::ReplyResult failure = replyCheck;
        const QByteArray b = varMap[_("data")].toByteArray();
        if (!b.isEmpty() && QString::fromUtf8(b).contains(_("/otn/login/init"))) {
            logMessage(_("当前登陆状态已失效，需要重新登陆"));
            emit orderFailed(_("登录态失效"));
            m_login.getLoginConf();
            failure = failure.withCategory(core::FailureCategory::SessionExpired,
                                           _("服务端返回登录页"));
        }
        const auto decision = handleOrderCheck(failure, flowkeys::kRetryCheckUser, _("校验登录状态"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    //qDebug() << varMap;
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        qDebug() << "data is empty";
        return core::orderflow::OrderEvent::Failed;
    }
    bool flag = data[QStringLiteral("flag")].toBool();
    if (!flag) {
        m_login.getLoginConf();
        logMessage(_("当前登陆状态已失效，需要重新登陆"));
        emit orderFailed(_("登录态失效"));
        qDebug() << "flag is false";
        const auto decision = handleOrderCheck(businessResult(replyCheck, core::FailureCategory::SessionExpired,
                           _("服务端未确认登录态")), flowkeys::kRetryCheckUser, _("校验登录状态"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowImpl::initDcReply(QNetworkReply *reply)
{
    applyOrderEvent(processInitDcReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processInitDcReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowInitializing, "initDc")) {
        return core::orderflow::OrderEvent::None;
    }
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryInitDc, _("初始化下单参数"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QString text = QString::fromUtf8(reply->readAll());
    //qDebug() << text;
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
            orderContext.submitRuntime.repeatSubmitToken = text.sliced(tokenPos + tokenRemaind.length(),
                                                                 tokenEndPos - (tokenPos + tokenRemaind.length()));
            // token 可以重放提交，不进日志。
            qDebug() << "repeatSubmitToken received, length" << orderContext.submitRuntime.repeatSubmitToken.size();
        }
    }

    orderContext.submitRuntime.purposeCodes.clear();
    orderContext.submitRuntime.trainLocation.clear();
    orderContext.submitRuntime.keyCheckIsChange.clear();
    orderContext.submitRuntime.leftTicketStr.clear();

    for (auto &token : tokenList) {
        tokenPos = text.indexOf(token, beginPos);
        if (tokenPos != -1) {
            int tokenEndPos = text.indexOf('\'', tokenPos + token.length());
            if (tokenEndPos != -1) {
                result = text.sliced(tokenPos + token.length(),
                                          tokenEndPos - (tokenPos + token.length()));
                if (token == _("'purpose_codes':'")) {
                    orderContext.submitRuntime.purposeCodes = result;
                } else if (token == _("'train_location':'")) {
                    orderContext.submitRuntime.trainLocation = result;
                } else if (token == _("'isAsync':'")) {
                    orderContext.submitRuntime.isAsync = result == "1";
                } else if (token == _("'key_check_isChange':'")) {
                    orderContext.submitRuntime.keyCheckIsChange = result;
                } else if (token == _("'leftTicketStr':'")) {
                    orderContext.submitRuntime.leftTicketStr = result;
                }
                //qDebug() << token << result;
            }
        }
    }

    if (!orderContext.submitRuntime.hasRequiredTokens()) {
        logMessage(_("下单失败，无法从服务器获取指定的参数！"));
        const auto decision = handleOrderCheck(businessResult(replyCheck, core::FailureCategory::Protocol, _("下单页面缺少必要参数")), flowkeys::kRetryInitDc, _("初始化下单参数"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    // 令牌一旦有效就显式交给支付域：它只在支付时读这一份，不再翻共享 SessionData。
    // 注入发生在本轮终态之前，支付域拿到的永远是最后一次成功的下单令牌。
    m_pay.setSubmitToken(orderContext.submitRuntime.repeatSubmitToken);
    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowImpl::submitOrderRequestReply(QNetworkReply *reply)
{
    applyOrderEvent(processSubmitOrderRequestReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processSubmitOrderRequestReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowSubmitting, "submitOrder")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    qDebug() << __FUNCTION__;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryCheckOrder, _("提交订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            if (messages[0].contains(_("\"../view/train_order.html\""))) {
                messages[0].replace(_(".."), _("https://kyfw.12306.cn/otn"));
            }
            logMessage(QStringLiteral("提交订单失败! 错误描述：%1").arg(messages[0]));
        }
        const auto decision = handleOrderCheck(classifyBusinessResult(replyCheck, messages.isEmpty() ? QString() : messages[0]), flowkeys::kRetryCheckOrder, _("提交订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowImpl::checkOrderInfoReply(QNetworkReply *reply)
{
    applyOrderEvent(processCheckOrderInfoReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processCheckOrderInfoReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowCheckingOrder, "checkOrder")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryCheckOrder, _("校验订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            logMessage(QStringLiteral("出票失败! 错误描述：%1").arg(messages[0]));
        }
        const auto decision = handleOrderCheck(classifyBusinessResult(replyCheck, messages.isEmpty() ? QString() : messages[0]), flowkeys::kRetryCheckOrder, _("校验订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool submitStatus = data[QStringLiteral("submitStatus")].toBool();
    if (!submitStatus) {
        bool isRelogin = data[QStringLiteral("isRelogin")].toBool();
        if (!isRelogin) {
            bool isNoActive = data[QStringLiteral("isNoActive")].toBool();
            QString errMsg = data[QStringLiteral("errMsg")].toString();
            if (isNoActive) {
                logMessage(errMsg);
            } else {
                bool checkSeatNum = data[QStringLiteral("checkSeatNum")].toBool();
                if (checkSeatNum) {
                    logMessage(QString(QStringLiteral("很抱歉，无法提交您的订单! 原因： %1")).arg(errMsg));
                } else {
                    logMessage(QString(QStringLiteral("出票失败! 原因： %1")).arg(errMsg));
                }
            }
        } else {
            // redirect to BASEURL PUBLICNAME + "view/index.html?random=" + new Date().getTime()
            logMessage(_("当前登陆状态已失效，需要重新登陆"));
            emit orderFailed(_("登录态失效"));
            m_login.getLoginConf();
        }
        const QString reason = data[QStringLiteral("errMsg")].toString();
        const core::ReplyResult failure = isRelogin
            ? businessResult(replyCheck, core::FailureCategory::SessionExpired, _("登录态失效"))
            : classifyBusinessResult(replyCheck, reason);
        const auto decision = handleOrderCheck(failure, flowkeys::kRetryCheckOrder, _("校验订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);    }
    logMessage(_("订单校验完成"));
    //int intervalTime = data[QStringLiteral("ifShowPassCodeTime")].toInt();
    canChooseSeats = data[QStringLiteral("canChooseSeats")].toString() == "Y";
    chooseSeat = data[QStringLiteral("choose_Seats")].toString();
    canChooseBeds = data[QStringLiteral("canChooseBeds")].toString() == "Y";
    isCanChooseMid = data[QStringLiteral("isCanChooseMid")].toString() == "Y";
    if (orderContext.submitRuntime.isAsync) {
        return core::orderflow::OrderEvent::Succeeded;
    }
    return core::orderflow::OrderEvent::ReadyToConfirm;
}

void OrderFlowImpl::getQueueCountReply(QNetworkReply *reply)
{
    applyOrderEvent(processGetQueueCountReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processGetQueueCountReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowCheckingQueue, "queueCount")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            logMessage(QStringLiteral("出票失败! 错误描述：%1").arg(messages[0]));
        }
        const auto decision = handleOrderCheck(classifyBusinessResult(replyCheck, messages.isEmpty() ? QString() : messages[0]), flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool isRelogin = data[QStringLiteral("isRelogin")].toBool();
    if (isRelogin) {
        logMessage(_("当前登陆状态已失效，需要重新登陆"));
        emit orderFailed(_("登录态失效"));
        m_login.getLoginConf();
        const auto decision = handleOrderCheck(businessResult(replyCheck, core::FailureCategory::SessionExpired, _("登录态失效")), flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);    }
    QStringList ticketList = data[_("ticket")].toString().split(',');
    QString disp;
    bool ok;
    QChar c = !orderDraft().submitSeatType.isEmpty() ?
                  orderDraft().submitSeatType[0].second : QChar('0');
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
                                          .arg(orderDraft().trainCode)
                                          .arg(config()->grabSetting.frozenSeconds));
            }
        } else {
            disp.append(_(", 无座余票%1").arg(ticketList[1]));
        }
    }
    if (!disp.isEmpty()) {
        logMessage(disp);
    }
    QString op_2 = data[_("op_2")].toString();
    if (op_2 == "true") {
        logMessage(_("目前排队人数已经超过余票张数, 无法下单！"));
        mayFrozenCurrentTrain(_("无法提交订单，该车次余票不足，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(businessResult(replyCheck, core::FailureCategory::BusinessRejected, _("排队人数超过余票")), flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);    }
    int countT = data[_("countT")].toInt();
    if (countT > 0) {
        logMessage(_("目前排队人数%1人").arg(countT));
    }
    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowImpl::confirmSingleReply(QNetworkReply *reply)
{
    applyOrderEvent(processConfirmSingleReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processConfirmSingleReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowConfirming, "confirm")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    //qDebug() << varMap;
    bool status = varMap[_("status")].toBool();
    if (!status) {
        logMessage(_("出票失败! 无法预订本次车票"));
        mayFrozenCurrentTrain(_("无法提交订单，未知错误，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(businessResult(replyCheck, core::FailureCategory::BusinessRejected, _("无法预订本次车票")), flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QVariantMap data = varMap[_("data")].toMap();
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        QString errMsg = data[QStringLiteral("errMsg")].toString();
        logMessage(QStringLiteral("出票失败! 原因：%1").arg(errMsg));
        if (errMsg.startsWith(_("对不起，由于您取消次数过多，今日将不能继续受理您的订票请求"))) {
            emit orderFailed(errMsg);
        }
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(classifyBusinessResult(replyCheck, errMsg), flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
    //orderContext.submitRuntime.submitSuccess = true;
    return core::orderflow::OrderEvent::Completed;
}

void OrderFlowImpl::confirmSingleForQueueReply(QNetworkReply *reply)
{
    applyOrderEvent(processConfirmSingleForQueueReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processConfirmSingleForQueueReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowConfirming, "confirm")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryOrderResult, _("确认订单排队"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    //qDebug() << varMap;
    bool status = varMap[_("status")].toBool();
    if (!status) {
        logMessage(_("出票失败! 无法预订本次车票"));
        mayFrozenCurrentTrain(_("无法提交订单，未知错误，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(businessResult(replyCheck, core::FailureCategory::BusinessRejected, _("无法预订本次车票")), flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QVariantMap data = varMap[_("data")].toMap();
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        QString errMsg = data[QStringLiteral("errMsg")].toString();
        logMessage(QStringLiteral("出票失败! 原因：%1").arg(errMsg));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(classifyBusinessResult(replyCheck, errMsg), flowkeys::kRetryOrderResult, _("确认订单排队"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);    }
    bool isAsync = data[_("isAsync")].toBool();
    if (isAsync) {
        return core::orderflow::OrderEvent::Succeeded;
    } else {
        logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
        //orderContext.submitRuntime.submitSuccess = true;
        return core::orderflow::OrderEvent::Completed;
    }
}

void OrderFlowImpl::queryOderWaitTimeReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowWaitingQueue, "waitingQueue")) {
        return;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        // 等待时间查询是只读步骤：瞬时错误退避重试，不把整轮下单判死。
        (void)handleOrderCheck(replyCheck, flowkeys::kRetryWaitOrder, _("查询订单等待时间"));
        return;
    }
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

void OrderFlowImpl::resultOrderForDcQueueReply(QNetworkReply *reply)
{
    applyOrderEvent(processResultOrderForDcQueueReply(reply));
}

core::orderflow::OrderEvent OrderFlowImpl::processResultOrderForDcQueueReply(QNetworkReply *reply)
{
    if (!m_orderStrategy.expect(OrderFlowCheckingResult, "orderResult")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryOrderResult, _("查询订票结果"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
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
        logMessage(errMsg.isEmpty() ?
                             _("出票失败! 未查询到订单结果，请尽快到12306官网确认订单状态") :
                             _("出票失败! 原因：%1").arg(errMsg));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(classifyBusinessResult(replyCheck, errMsg.isEmpty() ? _("未查询到订单结果") : errMsg), flowkeys::kRetryOrderResult, _("查询订票结果"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);    }
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        logMessage(_("出票失败"));
        const auto decision = handleOrderCheck(businessResult(replyCheck, core::FailureCategory::BusinessRejected, _("订单未提交成功")), flowkeys::kRetryOrderResult, _("查询订票结果"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QString orderId = waitOrderInfo[_("orderId")].toString();
    logMessage(_("出票成功! 订单号：%1, 为避免订单超时取消，请您尽快完成支付")
                        .arg(orderId));
    //orderContext.submitRuntime.submitSuccess = true;
    return core::orderflow::OrderEvent::Completed;
}

void OrderFlowImpl::checkFaceReply(QNetworkReply *reply)
{
    applyCandidateEvent(processCheckFaceReply(reply));
}

core::orderflow::CandidateEvent OrderFlowImpl::processCheckFaceReply(QNetworkReply *reply)
{
    if (!m_candidateStrategy.expect(CandidateFlowCheckingFace, "checkFace")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCheckFace, _("候补人证核验"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    //qDebug() << varMap;

    bool status = varMap[_("status")].toBool();
    if (!status) {
        QStringList messages = varMap[_("messages")].toStringList();
        QString m = messages.isEmpty() ? _("status is false") : messages[0];
        logMessage(_("候补下单时遇到错误: ") + m);
        //qDebug() << m;
        if (m.startsWith(_("目前您已有待支付的候补订单"))) {
            if (config()->candidateSetting.onlyCandidate) {
                return core::orderflow::CandidateEvent::ExistingOrder;
            } else {
                // 退出候补模式牵动勾选项与用户配置，统一交给界面线程的
                // closeCandidate 处理，网络线程不再直接写配置。
                emit candidateFinished(false, m, false);
        const auto decision = handleCandidateCheck(businessResult(replyCheck, core::FailureCategory::BusinessRejected, _("已有待支付候补订单")), flowkeys::kRetryCheckFace, _("候补人证核验"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);            }
        }
        const auto decision = handleCandidateCheck(classifyBusinessResult(replyCheck, m), flowkeys::kRetryCheckFace, _("候补人证核验"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    QVariantMap data = varMap[_("data")].toMap();
    bool login_flag = data[_("login_flag")].toBool();
    if (login_flag) {
        bool face_flag = data[_("face_flag")].toBool();
        QString face_check_code = data[_("face_check_code")].toString();
        if (face_flag == false) {
            bool is_show_qrcode = data[_("is_show_qrcode")].toBool();
            showCandidateWarn(face_check_code, is_show_qrcode);
            logMessage(_("候补下单时遇到错误: 人证核验未通过"));
            QStringList messages = varMap[_("messages")].toStringList();
            qDebug() << "candidate reply messages:" << int(messages.size()) << "items";
        const auto decision = handleCandidateCheck(businessResult(replyCheck, core::FailureCategory::BusinessRejected, _("人证核验未通过")), flowkeys::kRetryCheckFace, _("候补人证核验"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);        } else {
            return core::orderflow::CandidateEvent::Succeeded;
        }
    } else {
        qDebug() << "login flag is false";
        logMessage(_("候补下单时遇到错误: 用户未登陆"));
        emit candidateFinished(false, _("用户未登陆"), config()->candidateSetting.onlyCandidate);
        m_login.getLoginConf();
        QStringList messages = varMap[_("messages")].toStringList();
        qDebug() << "candidate reply messages:" << int(messages.size()) << "items";
        const auto decision = handleCandidateCheck(businessResult(replyCheck, core::FailureCategory::SessionExpired, _("候补用户未登录")), flowkeys::kRetryCheckFace, _("候补人证核验"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);    }
    return core::orderflow::CandidateEvent::None;
}

void OrderFlowImpl::submitCandidateOrderRequestReply(QNetworkReply *reply)
{
    applyCandidateEvent(processSubmitCandidateOrderRequestReply(reply));
}

core::orderflow::CandidateEvent OrderFlowImpl::processSubmitCandidateOrderRequestReply(QNetworkReply *reply)
{
    if (!m_candidateStrategy.expect(CandidateFlowSubmitting, "submitCandidate")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("提交候补需求"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    //qDebug() << varMap;

    QVariantMap data = varMap[_("data")].toMap();
    bool flag = data[_("flag")].toBool();
    if (flag) {
        return core::orderflow::CandidateEvent::Succeeded;
    } else {
        QString face_check_code = data[_("face_check_code")].toString();
        bool is_show_qrcode = data[_("is_show_qrcode")].toBool();
        showCandidateWarn(face_check_code, is_show_qrcode);
        const auto decision = handleCandidateCheck(classifyBusinessResult(replyCheck, face_check_code), flowkeys::kRetryCandidateQueue, _("提交候补需求"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);    }
}

void OrderFlowImpl::passengerInitApiReply(QNetworkReply *reply)
{
    applyCandidateEvent(processPassengerInitApiReply(reply));
}

core::orderflow::CandidateEvent OrderFlowImpl::processPassengerInitApiReply(QNetworkReply *reply)
{
    if (!m_candidateStrategy.expect(CandidateFlowInitializingPassengers, "initPassengers")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateInitPassengers, _("候补乘车人初始化"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    //qDebug() << varMap;

    QVariantMap data = varMap[_("data")].toMap();
    QList<QVariant> jzdhDiffSelect = data[_("jzdhDiffSelect")].toList();
    int endTime;
    if (jzdhDiffSelect.isEmpty()) {
        logMessage(_("服务器没有返回候补截止时间！"));
        const auto decision = handleCandidateCheck(businessResult(replyCheck, core::FailureCategory::Transient, _("服务端未返回候补截止时间")), flowkeys::kRetryCandidateInitPassengers, _("候补乘车人初始化"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    int endCandidateMinutes = candidateEndMinutes();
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
        logMessage(disp + dispTime);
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
        logMessage(_("已选择最接近的可用候补截止时间: %1").arg(m[s]));
        // 修正结果只落在本流程里，用户配置保持原样：原来的写法是网络线程
        // 直接改 config，属于跨线程写。
        candidateEndMinutesOverride = jzdhDiffSelect[s].toInt();
        return core::orderflow::CandidateEvent::Succeeded;
    } else {
        logMessage(_("无可选截止时间，候补流程提前结束！"));
        return core::orderflow::CandidateEvent::Failed;
    }
}

void OrderFlowImpl::getCandidateQueueNumReply(QNetworkReply *reply)
{
    applyCandidateEvent(processGetCandidateQueueNumReply(reply));
}

core::orderflow::CandidateEvent OrderFlowImpl::processGetCandidateQueueNumReply(QNetworkReply *reply)
{
    if (!m_candidateStrategy.expect(CandidateFlowCheckingQueue, "candidateQueue")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("查询候补排队"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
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
            // 12306 偶尔不返回席别代码，取首字符会越界，这里退化成空
            const QChar seatCode = seat_type_code.isEmpty() ? QChar() : seat_type_code[0];
            logMessage(_("车次：%1, 乘车日期：%2, 席别：%3 %4")
                                .arg(train_code, train_date,
                                     seatCode.isNull() ? _("未知席别") : seatTypeCodeToName(seatCode.toLatin1()),
                                     queue_info));
        }
    }
    // 额外的候补日期
    QString extraDate;
    QString extraDate2;
    bool hasExtraDate = false;
    // 这里要读 5 个字段，必须基于同一份快照：每次 config() 都可能拿到不同版本，
    // 拼出来的两个额外日期会自相矛盾（旧实现还因为引用失效存在 use-after-free）。
    const AppConfig::ConfigSnapshot cfg = config();
    QString curDate = cfg->getUserConfig().tourDate;
    if (cfg->candidateSetting.extraCandidateDateEn) {
        if (cfg->candidateSetting.extraCandidateDate != curDate) {
            extraDate = cfg->candidateSetting.extraCandidateDate;
            hasExtraDate = true;
        }
    }
    if (cfg->candidateSetting.extraCandidateDate2En) {
        if (cfg->candidateSetting.extraCandidateDate2 != curDate &&
            cfg->candidateSetting.extraCandidateDate2 != cfg->candidateSetting.extraCandidateDate) {
            extraDate2 = cfg->candidateSetting.extraCandidateDate2;
            hasExtraDate = true;
        }
    }
    if (!hasExtraDate) {
        return core::orderflow::CandidateEvent::Succeeded;
    } else {
        pendingCandidateDates.clear();
        struct CandidateDateInfo dInfo;
        dInfo.hasUpdate = false;
        if (!extraDate.isEmpty()) {
            dInfo.date = extraDate;
            candidateContext.candidateInfo.diffDateTrain.append(dInfo);
            pendingCandidateDates.append(extraDate);
        }
        if (!extraDate2.isEmpty()) {
            dInfo.date = extraDate2;
            candidateContext.candidateInfo.diffDateTrain.append(dInfo);
            pendingCandidateDates.append(extraDate2);
        }
        return core::orderflow::CandidateEvent::DiffDateRequired;
    }
}

void OrderFlowImpl::confirmHBReply(QNetworkReply *reply)
{
    applyCandidateEvent(processConfirmHBReply(reply));
}

core::orderflow::CandidateEvent OrderFlowImpl::processConfirmHBReply(QNetworkReply *reply)
{
    if (!m_candidateStrategy.expect(CandidateFlowConfirming, "confirmCandidate")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("确认候补"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    qDebug() << __FUNCTION__;
    //qDebug() << varMap;

    bool status = varMap[_("status")].toBool();
    if (!status) {
        QStringList messages = varMap[_("messages")].toStringList();
        if (!messages.isEmpty()) {
            logMessage(messages[0]);
        }
        return core::orderflow::CandidateEvent::Failed;
    }
    QVariantMap data = varMap[_("data")].toMap();
    if (data.isEmpty()) {
        logMessage(_("系统忙，请稍后再试！"));
        const auto decision = handleCandidateCheck(businessResult(replyCheck, core::FailureCategory::Transient, _("系统忙")), flowkeys::kRetryCandidateQueue, _("确认候补"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);    }
    QString msg = data[_("msg")].toString();
    if (!msg.isEmpty()) {
        logMessage(msg);
    }
    bool isAsync = data[_("isAsync")].toBool();
    bool flag = data[_("flag")].toBool();
    if (isAsync) {
        if (flag) {
            return core::orderflow::CandidateEvent::Succeeded;
        } else {
            if (!msg.isEmpty()) {
                logMessage(msg);
            }
            return core::orderflow::CandidateEvent::Failed;
        }
    } else {
        if (flag) {
            if (!msg.isEmpty()) {
                logMessage(msg);
            } else {
                logMessage(_("系统错误"));
            }
        }
        return core::orderflow::CandidateEvent::Failed;
    }
    return core::orderflow::CandidateEvent::None;
}

void OrderFlowImpl::candidateQueryQueueReply(QNetworkReply *reply)
{
    applyCandidateEvent(processCandidateQueryQueueReply(reply));
}

core::orderflow::CandidateEvent OrderFlowImpl::processCandidateQueryQueueReply(QNetworkReply *reply)
{
    if (!m_candidateStrategy.expect(CandidateFlowWaitingQueue, "candidateWaiting")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        // 退避重试期间先停掉原来的排队轮询，避免两套计时器同时发同一查询。
        if (replyCheck.isRetryable()) {
            m_candidateStrategy.stopPollTimer();
        }
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("查询候补结果"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    qDebug() << __FUNCTION__;
    //qDebug() << varMap;

    QVariantMap data = varMap[_("data")].toMap();
    if (data.isEmpty()) {
        logMessage(_("系统忙，请稍后再试！"));
        const auto decision = handleCandidateCheck(businessResult(replyCheck, core::FailureCategory::Transient, _("系统忙")), flowkeys::kRetryCandidateQueue, _("查询候补结果"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);    }
    int status = data[_("status")].toInt();
    QString msg = data[_("msg")].toString();
    if (!msg.isEmpty()) {
        logMessage(msg);
    }
    bool isAsync = data[_("isAsync")].toBool();
    bool flag = data[_("flag")].toBool();
    core::orderflow::CandidateEvent event = core::orderflow::CandidateEvent::None;
    if (isAsync) {
        if (flag) {
            if (status == 1) {
                // htmlHref.lineUpPayConfirm
                m_candidateStrategy.stopPollTimer();
                QString reserve_no = data[_("reserve_no")].toString();
                if (!prepareCandidateSuccess(reserve_no)) {
                    return core::orderflow::CandidateEvent::Failed;
                }
                event = core::orderflow::CandidateEvent::Completed;
            } else if (status == -1) {
                logMessage(!msg.isEmpty() ? msg : _("排队失败！"));
        const auto decision = handleCandidateCheck(classifyBusinessResult(replyCheck, msg.isEmpty() ? _("排队失败") : msg), flowkeys::kRetryCandidateQueue, _("查询候补结果"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
            } else {
                int waitTime = data[_("waitTime")].toInt();
                int mins = waitTime / 60;
                int secs = waitTime % 60;
                logMessage(_("12306系统正在处理中，预计等待时间%1").arg(mins > 0 ?
                                                       _("%1分%2秒").arg(mins).arg(secs) :
                                                       _("%1秒").arg(secs)));
                m_candidateStrategy.startPollTimer(mins > 0 ? 10000 : 1000, [this]() {
                    applyCandidateEvent(core::orderflow::CandidateEvent::Retry);
                });
            }
        } else {
            logMessage(!msg.isEmpty() ? msg : _("系统错误"));
            return core::orderflow::CandidateEvent::Failed;
        }
    } else {
        if (flag) {
            // htmlHref.lineUpPayConfirm
            QString reserve_no = data[_("reserve_no")].toString();
            if (!prepareCandidateSuccess(reserve_no)) {
                return core::orderflow::CandidateEvent::Failed;
            }
            event = core::orderflow::CandidateEvent::Completed;
        } else {
            logMessage(!msg.isEmpty() ? msg : _("系统错误"));
            return core::orderflow::CandidateEvent::Failed;
        }
        m_candidateStrategy.stopPollTimer();
    }
    return event;
}
