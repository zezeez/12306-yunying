#include "net/orderflow/orderflowcontroller.h"

#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/selection/analysis.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/transport/httptransport.h"

#include "core/domain/seat_type_catalog.h"

#include <QRegularExpression>

using namespace core::orderflow;

namespace {

// 12306 的错误文案偶尔带 HTML 标签（相对链接、乃至未闭合的标签）。
// 这些字符串最终进了日志栏，按富文本解释会让服务端内容决定界面样式。
// 统一去掉标签、把订单链接展开成完整 URL，日志里只保留纯文本。
QString plainServerMessage(const QString &raw)
{
    static const QRegularExpression htmlTag(QStringLiteral("<[^>]*>"));
    QString text = raw;
    text.remove(htmlTag);
    if (raw.contains(QStringLiteral("train_order.html"), Qt::CaseInsensitive)) {
        text += QStringLiteral(" https://kyfw.12306.cn/otn/view/train_order.html");
    }
    return text;
}

} // namespace

void OrderFlowController::checkUserReply(QNetworkReply *reply)
{
    applyEvent(processCheckUserReply(reply));
}

OrderEvent OrderFlowController::processCheckUserReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowCheckingUser, "checkUser")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        core::ReplyResult failure = replyCheck;
        const QByteArray b = varMap[_("data")].toByteArray();
        if (!b.isEmpty() && QString::fromUtf8(b).contains(_("/otn/login/init"))) {
            logMessage(_("当前登陆状态已失效，需要重新登陆"));
            m_login.reportSessionLost();
            failure = failure.withCategory(core::FailureCategory::SessionExpired,
                                           _("登录态失效"));
        }
        const auto decision = handleOrderCheck(failure, flowkeys::kRetryCheckUser, _("校验登录状态"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        recordFailure(m_context, core::FailureCategory::Protocol, _("登录校验返回为空"));
        return core::orderflow::OrderEvent::Failed;
    }
    bool flag = data[QStringLiteral("flag")].toBool();
    if (!flag) {
        m_login.reportSessionLost();
        logMessage(_("当前登陆状态已失效，需要重新登陆"));
        const auto decision = handleOrderCheck(businessReply(replyCheck,
                           core::FailureCategory::SessionExpired, _("登录态失效")),
                           flowkeys::kRetryCheckUser, _("校验登录状态"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowController::initDcReply(QNetworkReply *reply)
{
    applyEvent(processInitDcReply(reply));
}

OrderEvent OrderFlowController::processInitDcReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowInitializing, "initDc")) {
        return core::orderflow::OrderEvent::None;
    }
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryInitDc, _("初始化下单参数"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QString text = QString::fromUtf8(reply->readAll());
    QString tokenRemaind = _("globalRepeatSubmitToken = '");
    QString ticketInfoForPassengerForm = _("ticketInfoForPassengerForm");
    int beginPos = static_cast<int>(text.indexOf(ticketInfoForPassengerForm));
    QStringList tokenList = {
        _("'purpose_codes':'"),
        _("'train_location':'"),
        _("'isAsync':'"),
        _("'key_check_isChange':'"),
        _("'leftTicketStr':'")
    };
    QString result;

    int tokenPos = static_cast<int>(text.indexOf(tokenRemaind));
    if (tokenPos != -1) {
        int tokenEndPos = static_cast<int>(text.indexOf('\'', tokenPos + tokenRemaind.length()));
        if (tokenEndPos != -1) {
            m_context.submitRuntime.repeatSubmitToken =
                text.sliced(tokenPos + tokenRemaind.length(),
                            tokenEndPos - (tokenPos + tokenRemaind.length()));
            // token 可以重放提交：只留在本轮上下文里，不进任何日志。
        }
    }

    m_context.submitRuntime.purposeCodes.clear();
    m_context.submitRuntime.trainLocation.clear();
    m_context.submitRuntime.keyCheckIsChange.clear();
    m_context.submitRuntime.leftTicketStr.clear();

    for (auto &token : tokenList) {
        tokenPos = static_cast<int>(text.indexOf(token, beginPos));
        if (tokenPos != -1) {
            int tokenEndPos = static_cast<int>(text.indexOf('\'', tokenPos + token.length()));
            if (tokenEndPos != -1) {
                result = text.sliced(tokenPos + token.length(),
                                     tokenEndPos - (tokenPos + token.length()));
                if (token == _("'purpose_codes':'")) {
                    m_context.submitRuntime.purposeCodes = result;
                } else if (token == _("'train_location':'")) {
                    m_context.submitRuntime.trainLocation = result;
                } else if (token == _("'isAsync':'")) {
                    m_context.submitRuntime.isAsync = result == "1";
                } else if (token == _("'key_check_isChange':'")) {
                    m_context.submitRuntime.keyCheckIsChange = result;
                } else if (token == _("'leftTicketStr':'")) {
                    m_context.submitRuntime.leftTicketStr = result;
                }
            }
        }
    }

    if (!m_context.submitRuntime.hasRequiredTokens()) {
        logMessage(_("下单失败，无法从服务器获取指定的参数！"));
        const auto decision = handleOrderCheck(businessReply(replyCheck,
                           core::FailureCategory::Protocol, _("下单页面缺少必要参数")),
                           flowkeys::kRetryInitDc, _("初始化下单参数"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    // 令牌一旦有效就显式交给支付域：它只在支付时读这一份，不再翻共享 SessionData。
    // 注入发生在本轮终态之前，支付域拿到的永远是最后一次成功的下单令牌。
    m_pay.setSubmitToken(m_context.submitRuntime.repeatSubmitToken);
    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowController::submitOrderRequestReply(QNetworkReply *reply)
{
    applyEvent(processSubmitOrderRequestReply(reply));
}

OrderEvent OrderFlowController::processSubmitOrderRequestReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowSubmitting, "submitOrder")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryCheckOrder, _("提交订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        const QString message = plainServerMessage(messages.isEmpty() ? QString() : messages[0]);
        if (!message.isEmpty()) {
            logMessage(QStringLiteral("提交订单失败! 错误描述：%1").arg(message));
        }
        const auto decision = handleOrderCheck(classifyBusinessReply(replyCheck, message),
                                               flowkeys::kRetryCheckOrder, _("提交订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowController::checkOrderInfoReply(QNetworkReply *reply)
{
    applyEvent(processCheckOrderInfoReply(reply));
}

OrderEvent OrderFlowController::processCheckOrderInfoReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowCheckingOrder, "checkOrder")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryCheckOrder, _("校验订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        const QString message = plainServerMessage(messages.isEmpty() ? QString() : messages[0]);
        if (!message.isEmpty()) {
            logMessage(QStringLiteral("出票失败! 错误描述：%1").arg(message));
        }
        const auto decision = handleOrderCheck(classifyBusinessReply(replyCheck, message),
                                               flowkeys::kRetryCheckOrder, _("校验订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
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
            m_login.reportSessionLost();
        }
        const QString reason = data[QStringLiteral("errMsg")].toString();
        const core::ReplyResult failure = isRelogin
            ? businessReply(replyCheck, core::FailureCategory::SessionExpired, _("登录态失效"))
            : classifyBusinessReply(replyCheck, reason);
        const auto decision = handleOrderCheck(failure, flowkeys::kRetryCheckOrder, _("校验订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    logMessage(_("订单校验完成"));
    // 选座/选铺能力属于本轮：写进轮次暂存，下一轮不会读到这一轮的值。
    core::orderflow::OrderRoundState &state = round();
    state.canChooseSeats = data[QStringLiteral("canChooseSeats")].toString() == "Y";
    state.chooseSeat = data[QStringLiteral("choose_Seats")].toString();
    state.canChooseBeds = data[QStringLiteral("canChooseBeds")].toString() == "Y";
    state.isCanChooseMid = data[QStringLiteral("isCanChooseMid")].toString() == "Y";
    if (m_context.submitRuntime.isAsync) {
        // 正常流程：Succeeded → CheckingQueue → getQueueCount → confirmSingleForQueue。
        // 快速提交：跳过 getQueueCount，改派 ReadyToConfirm 走 CheckingOrder → Confirming，
        // 由该边动作按 isAsync 选择 confirmSingleForQueue（异步）或 confirmSingle（同步）。
        if (config()->grabSetting.fastSubmit) {
            logMessage(_("快速提交：跳过排队查询，直接确认订单"));
            return core::orderflow::OrderEvent::ReadyToConfirm;
        }
        return core::orderflow::OrderEvent::Succeeded;
    }
    return core::orderflow::OrderEvent::ReadyToConfirm;
}

void OrderFlowController::getQueueCountReply(QNetworkReply *reply)
{
    applyEvent(processGetQueueCountReply(reply));
}

OrderEvent OrderFlowController::processGetQueueCountReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowCheckingQueue, "queueCount")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        const QString message = plainServerMessage(messages.isEmpty() ? QString() : messages[0]);
        if (!message.isEmpty()) {
            logMessage(QStringLiteral("出票失败! 错误描述：%1").arg(message));
        }
        const auto decision = handleOrderCheck(classifyBusinessReply(replyCheck, message),
                                               flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool isRelogin = data[QStringLiteral("isRelogin")].toBool();
    if (isRelogin) {
        logMessage(_("当前登陆状态已失效，需要重新登陆"));
        m_login.reportSessionLost();
        const auto decision = handleOrderCheck(businessReply(replyCheck,
            core::FailureCategory::SessionExpired, _("登录态失效")),
            flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    bool ok;
    QString disp;
    QString ticket = data[_("ticket")].toString();
    if (!ticket.isEmpty()) {
        QStringList ticketList = ticket.split(',');
        QChar c = !orderDraft().submitSeatType.isEmpty()
                      ? orderDraft().submitSeatType[0].second
                      : core::SeatTypeCatalog::unsupportedCode();
        int totalRemain = 0;
        int remain = ticketList[0].toInt(&ok);
        if (ok) {
            disp.append(_("本次列车%1余票%2张").arg(core::SeatTypeCatalog::nameOfSubmitCode(c))
                            .arg(remain));
            totalRemain = remain;
        } else {
            disp.append(_("本次列车%1余票%2").arg(core::SeatTypeCatalog::nameOfSubmitCode(c),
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
    } else {
        disp = _("本次查询未返回实时余票信息");
    }
    int countT = data[_("countT")].toInt(&ok);
    if (ok) {
        disp +=_(", 目前排队人数%1人").arg(countT);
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
        const auto decision = handleOrderCheck(businessReply(replyCheck,
            core::FailureCategory::BusinessRejected, _("排队人数超过余票")),
            flowkeys::kRetryQueueCount, _("查询实时余票"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    return core::orderflow::OrderEvent::Succeeded;
}

void OrderFlowController::confirmSingleReply(QNetworkReply *reply)
{
    applyEvent(processConfirmSingleReply(reply));
}

OrderEvent OrderFlowController::processConfirmSingleReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowConfirming, "confirm")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        logMessage(_("出票失败! 无法预订本次车票"));
        mayFrozenCurrentTrain(_("无法提交订单，未知错误，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(businessReply(replyCheck,
            core::FailureCategory::BusinessRejected, _("无法预订本次车票")),
            flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        QString errMsg = data[QStringLiteral("errMsg")].toString();
        logMessage(QStringLiteral("出票失败! 原因：%1").arg(errMsg));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(classifyBusinessReply(replyCheck, errMsg),
            flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
    return core::orderflow::OrderEvent::Completed;
}

void OrderFlowController::confirmSingleForQueueReply(QNetworkReply *reply)
{
    applyEvent(processConfirmSingleForQueueReply(reply));
}

OrderEvent OrderFlowController::processConfirmSingleForQueueReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowConfirming, "confirm")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryOrderResult, _("确认订单排队"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        logMessage(_("出票失败! 无法预订本次车票"));
        mayFrozenCurrentTrain(_("无法提交订单，未知错误，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(businessReply(replyCheck,
            core::FailureCategory::BusinessRejected, _("无法预订本次车票")),
            flowkeys::kRetryQueueCount, _("确认订单"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool submitStatus = data[_("submitStatus")].toBool();
    if (!submitStatus) {
        QString errMsg = data[QStringLiteral("errMsg")].toString();
        logMessage(QStringLiteral("出票失败! 原因：%1").arg(errMsg));
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        const auto decision = handleOrderCheck(classifyBusinessReply(replyCheck, errMsg),
            flowkeys::kRetryOrderResult, _("确认订单排队"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }
    bool isAsync = data[QStringLiteral("isAsync")].toBool();
    if (isAsync) {
        return core::orderflow::OrderEvent::Succeeded;
    } else {
        logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
        return core::orderflow::OrderEvent::Completed;
    }
}

void OrderFlowController::queryOderWaitTimeReply(QNetworkReply *reply)
{
    applyEvent(processQueryOrderWaitTimeReply(reply));
}

OrderEvent OrderFlowController::processQueryOrderWaitTimeReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowWaitingQueue, "waitingQueue")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        // 等待时间查询是只读步骤：瞬时错误退避重试，不把整轮下单判死。
        // 失败判定必须交回状态机，否则"重试预算耗尽"这类终态走不到，流程卡在 WaitingQueue。
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryWaitOrder, _("查询订单等待时间"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    core::orderflow::OrderRoundState &state = round();
    state.waitOrderInfo = varMap[_("data")].toMap();
    const bool queryOrderWaitTimeStatus = state.waitOrderInfo[_("queryOrderWaitTimeStatus")].toBool();
    if (!queryOrderWaitTimeStatus) {
        // 回包没给出有效排队状态：当作瞬时异常退避重试，不再静默返回 None
        // （静默返回既停不掉旧定时器、也不推进状态，会卡在 WaitingQueue）。
        const auto decision = handleOrderCheck(
            businessReply(replyCheck, core::FailureCategory::Transient, _("查询订单等待时间无结果")),
            flowkeys::kRetryWaitOrder, _("查询订单等待时间"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    const int waitTime = state.waitOrderInfo[_("waitTime")].toInt();
    state.waitTime = waitTime;
    int d = static_cast<int>(waitTime / 1.5);
    d = d > 60 ? 60 : d;
    const int n = waitTime - d;
    // 仅用于展示/兼容，状态推进改由回包驱动，不再依赖本地倒计时追这个值。
    state.nextRequestOrderStatusTime = n > 0 ? n : 1;

    // 回包驱动：终态哨兵直接在这里判定并推进状态机。失效场景：靠本地倒计时减到
    // 0 才判定；但 waitTime 初值 1、仅 >1 才递减，永远到不了 0，成功/失败信号
    // 全丢了，流程卡在 WaitingQueue。
    // -1 是排队完成的唯一哨兵。注意 -100 不是成功：master 的
    // queryOderWaitTimeReply 用 `waitTime != -100` 把它过滤掉，含义是"本次没有
    // 排队结果，继续等"。若把 -100 当成功，服务端尚未真正出票时就进 resultOrder
    // 唤起支付，会被回以"系统忙，请稍后重试"（表现为出票成功但支付被拒）。
    if (waitTime == -1) {
        // 排队完成且已拿到 orderId，直接进成功终态（停抓票/提示/自动支付）。
        // resultOrderForDcQueue 的 status/submitStatus 恒不代表成败，改为
        // completeOrderSuccess() 里的旁路日志请求，不再串行等它、也不让它判失败。
        m_strategy.stopPollTimer();
        const QString orderId = state.waitOrderInfo[_("orderId")].toString();
        if (!orderId.isEmpty()) {
            logMessage(_("出票成功! 订单号：%1, 为避免订单超时取消，请您尽快完成支付")
                           .arg(orderId));
        } else {
            logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
        }
        return core::orderflow::OrderEvent::Completed;
    }
    if (waitTime == -100) {
        // 本次无排队结果：继续轮询，等同"正在处理中"，绝不推进到成功。
        logMessage(_("12306系统正在处理中，请稍等..."));
        m_strategy.startPollTimer(1000, [this]() {
            applyEvent(core::orderflow::OrderEvent::Retry);
        });
        return core::orderflow::OrderEvent::None;
    }
    if (waitTime == -2 || waitTime == -3) {
        m_strategy.stopPollTimer();
        if (waitTime == -3) {
            logMessage(_("哎呀,订票失败! 订单已撤销"));
            recordFailure(m_context, core::FailureCategory::BusinessRejected, _("订单已撤销"));
        } else {
            const QString msg = state.waitOrderInfo[_("msg")].toString();
            logMessage(_("订票失败! 原因：%1").arg(msg));
            recordFailure(m_context, core::FailureCategory::BusinessRejected,
                          msg.isEmpty() ? _("订票失败") : msg);
        }
        mayFrozenCurrentTrain(_("无法提交订单，把%1加入冻结列表%2秒")
                                  .arg(orderDraft().trainCode)
                                  .arg(config()->grabSetting.frozenSeconds));
        return core::orderflow::OrderEvent::Failed;
    }

    // 正数：仍在排队。按服务端给的等待时间安排下一次查询（回包驱动轮询），
    // 与候补流程 processCandidateQueryQueueReply() 同一形状。间隔到点后由
    // Retry 自环重新发查询，回包再重排，形成"回包→定时器→查询→回包"闭环。
    if (waitTime <= 5) {
        logMessage(_("12306系统正在处理中，请稍等..."));
    } else if (waitTime <= 30 * 60) {
        const int minute = waitTime / 60;
        logMessage(_("12306系统正在处理中，最新预估等待时间%1，请耐心等待...")
                       .arg(_("%1分").arg(minute > 1 ? minute : 1)));
    } else {
        logMessage(_("12306系统正在处理中，预计等待时间超过30分钟，请耐心等待..."));
    }
    m_strategy.startPollTimer(waitTime >= 60 ? 10000 : 1000, [this]() {
        applyEvent(core::orderflow::OrderEvent::Retry);
    });
    return core::orderflow::OrderEvent::None;
}

void OrderFlowController::resultOrderForDcQueueReply(QNetworkReply *reply)
{
    applyEvent(processResultOrderForDcQueueReply(reply));
}

OrderEvent OrderFlowController::processResultOrderForDcQueueReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(OrderFlowCheckingResult, "orderResult")) {
        return core::orderflow::OrderEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        // 回执查询是只读步骤：瞬时错误退避重试，不把已经订上的票判死。
        const auto decision = handleOrderCheck(replyCheck, flowkeys::kRetryOrderResult, _("查询订票结果"));
        return decision.value_or(core::orderflow::OrderEvent::Failed);
    }

    // resultOrderForDcQueue 是最终回执：能走到这一步，前提是前面 queryOrderWaitTime
    // 已经返回 orderId（排队完成），票已经订上。这个接口的 status / submitStatus
    // 业务字段不代表成败——master 的 NetHelper::resultOrderForDcQueueReply 对
    // status=false、submitStatus=false、submitStatus=true 一律判"出票成功"。
    // 尤其 submitStatus=false 常伴随"网络传输异常/未完成订单，请到官网确认"文案，
    // 那是提示用户去支付，而不是下单失败；重构时把它当失败是回归。
    const QString orderId = currentRound().waitOrderInfo[_("orderId")].toString();
    if (!orderId.isEmpty()) {
        logMessage(_("出票成功! 订单号：%1, 为避免订单超时取消，请您尽快完成支付")
                       .arg(orderId));
    } else {
        logMessage(_("出票成功! 为避免订单超时取消，请您尽快完成支付"));
    }
    return core::orderflow::OrderEvent::Completed;
}
