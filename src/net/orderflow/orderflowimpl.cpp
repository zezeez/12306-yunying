#include "net/orderflow/orderflowimpl.h"
#include "net/payclient.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "12306.h"
#include "core/analysis/analysis.h"
#include "core/protocol/traininfoparser.h"

#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QTimer>

#include <algorithm>
#include <climits>
#include "net/httptransport.h"

using namespace core::orderflow;


OrderFlowImpl::OrderFlowImpl(NetHelper &owner)
    : owner(owner),
      sessionData(owner.sessionData()),
      frozenTrain(owner.frozenTrain),
      queryLeftTicketUrl(owner.queryLeftTicketUrl)
{
    configureOrderMachines();
}

AppConfig::ConfigSnapshot OrderFlowImpl::config() const
{
    // 一轮流程只冻结一次配置（见 apply*Event 里的 startingRound）：流程内的每个步骤
    // 都读同一份快照，用户中途改设置不会让后半段换成新值。只有流程还没开始时才回落
    // 到实时配置。
    const core::orderflow::FlowContext &ctx =
        candidateFlow.isActive() ? candidateContext : orderContext;
    if (ctx.config) {
        return ctx.config;
    }
    return AppConfig::instance().snapshot();
}

int OrderFlowImpl::candidateEndMinutes() const
{
    // 流程内被服务端修正过的档位优先；没有修正时用用户配置。
    return candidateEndMinutesOverride >= 0
               ? candidateEndMinutesOverride
               : config()->candidateSetting.selectedEndCandidateMinutes;
}

OrderFlowImpl::~OrderFlowImpl()
{
    // 两个计时器由本对象创建，也由本对象销毁；此前它们挂在 NetHelper 上，
    // 创建点在流程实现里、销毁点在 NetHelper 析构里，是一处隐式的跨类约定。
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

void OrderFlowImpl::configureOrderMachines()
{
    // 两个流程的失败/取消清理都挂在这里：进入终态时状态机调用一次，
    // 各 reply 处理函数只负责返回 Failed 事件。
    orderFlow.setTerminalHandler(
        [this](core::orderflow::OrderFlowState state) { onOrderFlowTerminal(state); });
    candidateFlow.setTerminalHandler(
        [this](core::orderflow::CandidateFlowState state) { onCandidateFlowTerminal(state); });

    // 状态机自己决定下一步；这里只给已有的边挂动作，动作只报告这一步成功或失败。
    auto onOrder = [this](core::orderflow::OrderFlowState from, core::orderflow::OrderFlowState to,
                          const core::orderflow::OrderFlow::Action &action) {
        orderFlow.setAction(from, to, action);
    };
    auto onCandidate = [this](core::orderflow::CandidateFlowState from, core::orderflow::CandidateFlowState to,
                              const core::orderflow::CandidateFlow::Action &action) {
        candidateFlow.setAction(from, to, action);
    };

    const core::orderflow::OrderFlowState orderEntryStates[] = {
        OrderFlowIdle, OrderFlowSucceeded, OrderFlowFailed, OrderFlowCancelled
    };
    for (core::orderflow::OrderFlowState state : orderEntryStates) {
        onOrder(state, OrderFlowCheckingUser,
                [this](core::orderflow::FlowContext &) { return requestCheckUser(); });
    }
    onOrder(OrderFlowCheckingUser, OrderFlowSubmitting,
            [this](core::orderflow::FlowContext &) { return submitOrderRequest(); });
    onOrder(OrderFlowSubmitting, OrderFlowInitializing,
            [this](core::orderflow::FlowContext &) { return initDc(); });
    onOrder(OrderFlowInitializing, OrderFlowCheckingOrder,
            [this](core::orderflow::FlowContext &) { return checkOrderInfo(); });
    onOrder(OrderFlowCheckingOrder, OrderFlowCheckingQueue,
            [this](core::orderflow::FlowContext &) { return getQueueCount(); });
    onOrder(OrderFlowCheckingOrder, OrderFlowConfirming,
            [this](core::orderflow::FlowContext &) { return confirmSingle(); });
    onOrder(OrderFlowCheckingQueue, OrderFlowConfirming,
            [this](core::orderflow::FlowContext &) { return confirmSingleForQueue(); });
    onOrder(OrderFlowConfirming, OrderFlowWaitingQueue,
            [this](core::orderflow::FlowContext &) { return startOrderWaitingQueue(); });
    onOrder(OrderFlowConfirming, OrderFlowSucceeded,
            [this](core::orderflow::FlowContext &) { return completeOrderSuccess(); });
    onOrder(OrderFlowWaitingQueue, OrderFlowCheckingResult,
            [this](core::orderflow::FlowContext &) { return requestOrderResult(); });
    onOrder(OrderFlowCheckingResult, OrderFlowSucceeded,
            [this](core::orderflow::FlowContext &) { return completeOrderSuccess(); });

    const core::orderflow::CandidateFlowState candidateEntryStates[] = {
        CandidateFlowIdle, CandidateFlowSucceeded, CandidateFlowFailed,
        CandidateFlowCancelled
    };
    onCandidate(CandidateFlowWaitingDiffDate, CandidateFlowCheckingFace,
                [this](core::orderflow::FlowContext &) { return chechFace(); });
    for (core::orderflow::CandidateFlowState state : candidateEntryStates) {
        onCandidate(state, CandidateFlowCheckingFace,
                    [this](core::orderflow::FlowContext &) { return chechFace(); });
        onCandidate(state, CandidateFlowConfirming,
                    [this](core::orderflow::FlowContext &) { return confirmHB(); });
    }
    onCandidate(CandidateFlowCheckingFace, CandidateFlowSubmitting,
                [this](core::orderflow::FlowContext &) { return submitCandidateOrderRequest(); });
    onCandidate(CandidateFlowCheckingFace, CandidateFlowSucceeded,
                [this](core::orderflow::FlowContext &) { return completeExistingCandidateSuccess(); });
    onCandidate(CandidateFlowSubmitting, CandidateFlowInitializingPassengers,
                [this](core::orderflow::FlowContext &) { return passengerInitApi(); });
    onCandidate(CandidateFlowInitializingPassengers, CandidateFlowCheckingQueue,
                [this](core::orderflow::FlowContext &) { return getCandidateQueueNum(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateFlowConfirming,
                [this](core::orderflow::FlowContext &) { return confirmHB(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateFlowWaitingDiffDate,
                [this](core::orderflow::FlowContext &) { return startCandidateDiffDateQueries(); });
    onCandidate(CandidateFlowWaitingDiffDate, CandidateFlowConfirming,
                [this](core::orderflow::FlowContext &) { return confirmHB(); });
    onCandidate(CandidateFlowConfirming, CandidateFlowWaitingQueue,
                [this](core::orderflow::FlowContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateFlowWaitingQueue,
                [this](core::orderflow::FlowContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateFlowSucceeded,
                [this](core::orderflow::FlowContext &) { return completeCandidateSuccess(); });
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

core::orderflow::DispatchResult OrderFlowImpl::applyOrderEvent(core::orderflow::OrderEvent event)
{
    if (event == core::orderflow::OrderEvent::Begin && !orderFlow.isActive()) {
        orderContext.config = AppConfig::instance().snapshot();
    }
    const core::orderflow::DispatchResult result = orderFlow.dispatch(event, orderContext);
    reportDispatchResult(_("购票"), static_cast<int>(event),
                         event == core::orderflow::OrderEvent::None, result);
    return result;
}

core::orderflow::DispatchResult OrderFlowImpl::applyCandidateEvent(core::orderflow::CandidateEvent event)
{
    // Begin 与 Resume 都是“开一轮候补”，同样在派发前冻结配置。
    if ((event == core::orderflow::CandidateEvent::Begin
         || event == core::orderflow::CandidateEvent::Resume)
        && !candidateFlow.isActive()) {
        candidateContext.config = AppConfig::instance().snapshot();
    }
    const core::orderflow::DispatchResult result = candidateFlow.dispatch(event, candidateContext);
    reportDispatchResult(_("候补"), static_cast<int>(event),
                         event == core::orderflow::CandidateEvent::None, result);
    return result;
}

// 状态机把「事件没对应转移」和「边上的动作失败」都表达成返回值，但网络层原先 25 处
// 调用全部丢弃它，于是被拒绝的事件只剩 core 里一条 qWarning。这里统一消费：
// - Accepted：正常推进，不记日志；
// - None 事件：本步不推进状态，dispatch 必然 Rejected，属正常，不记日志；
// - Rejected：当前状态没有这条边。典型来源是迟到的回调（上一轮流程已结束）或界面
//   重复触发，记一条日志便于和「请求真的失败」区分；
// - ActionFailedTerminated：动作返回 false，状态机已按 err 边收尾，终态钩子已跑；
// - ActionFailedNoTerminalEdge：动作返回 false，但该状态没有 Failed 边，状态未动、
//   终态钩子没跑，这里要显式提示“流程没被收尾”，让调用方/用户看到差异。
void OrderFlowImpl::reportDispatchResult(const QString &domain, int event, bool isNone,
                                         core::orderflow::DispatchResult result)
{
    if (result == core::orderflow::DispatchResult::Accepted || isNone) {
        return;
    }
    if (result == core::orderflow::DispatchResult::Rejected) {
        owner.logMessage(_("%1流程忽略了事件 %2：当前状态没有对应转移").arg(domain).arg(event));
        return;
    }
    if (result == core::orderflow::DispatchResult::ActionFailedTerminated) {
        owner.logMessage(_("%1流程的事件 %2 执行动作失败，流程已按失败收尾").arg(domain).arg(event));
    } else {
        owner.logMessage(_("%1流程的事件 %2 执行动作失败，当前状态没有失败出口，流程状态未变")
                             .arg(domain).arg(event));
    }
}

bool OrderFlowImpl::isOrderFlow(core::orderflow::OrderFlowState state) const
{
    if (orderFlow.state() != state) {
        qWarning() << "Ignored order callback in state"
                   << static_cast<int>(orderFlow.state()) << "expected"
                   << static_cast<int>(state);
        return false;
    }
    return true;
}

bool OrderFlowImpl::isCandidateFlow(core::orderflow::CandidateFlowState state) const
{
    if (candidateFlow.state() != state) {
        qWarning() << "Ignored candidate callback in state"
                   << static_cast<int>(candidateFlow.state()) << "expected"
                   << static_cast<int>(state);
        return false;
    }
    return true;
}

std::function<void(QNetworkReply *)> OrderFlowImpl::orderReply(std::function<void(QNetworkReply *)> handler)
{
    const quint64 epoch = m_flowEpoch;
    return [this, epoch, handler](QNetworkReply *reply) {
        if (epoch != m_flowEpoch) {
            // 上一轮已停止/已重开：这一份回包属于过期流程，丢弃比误推进安全。
            qInfo() << "drop stale order reply from previous flow";
            return;
        }
        handler(reply);
    };
}

void OrderFlowImpl::stopAndDeleteOrderTimer()
{
    if (!queryOrderTimer) {
        return;
    }
    queryOrderTimer->stop();
    delete queryOrderTimer;
    queryOrderTimer = nullptr;
}

void OrderFlowImpl::stopAndDeleteCandidateTimer()
{
    if (!queryCandidateTimer) {
        return;
    }
    queryCandidateTimer->stop();
    delete queryCandidateTimer;
    queryCandidateTimer = nullptr;
}

void OrderFlowImpl::stopTicketFlows()
{
    if (orderFlow.isActive()) {
        applyOrderEvent(core::orderflow::OrderEvent::Cancelled);
    }
    if (candidateFlow.isActive()) {
        applyCandidateEvent(core::orderflow::CandidateEvent::Cancelled);
    }
    stopAndDeleteOrderTimer();
    stopAndDeleteCandidateTimer();
    // 取消只把活动状态带到 Cancelled，终态（Succeeded/Failed）不会自己回 Idle，
    // 所以停止任务后统一复位，下一轮抢票从干净状态开始。
    resetFlows();
}

void OrderFlowImpl::checkUser()
{
    // 一轮下单开始：把这次流程的身份与令牌放进上下文，后面的动作都从这里取。
    // 换代次，让上一轮（可能以 Succeeded 结束、没有经过 resetFlows）的迟到回包失效。
    ++m_flowEpoch;
    orderContext.clear();
    orderContext.sessionId = sessionData.getUamtk();
    orderContext.token = sessionData.submitTicketInfo.repeatSubmitToken;
    applyOrderEvent(core::orderflow::OrderEvent::Begin);
}

void OrderFlowImpl::handleError()
{
    // 清理由状态机的终态钩子统一做，这里只负责把还活着的流程推到 Failed。
    // 两个流程各自持有状态：登录失效时如果只推订单流，候补流会停在排队/确认中间态，
    // 之后的回调继续按旧状态推进，界面上看起来“候补还在跑”。
    // 已经在终态的一侧不再派发，避免迟到的错误把同一轮清理做第二遍。
    if (orderFlow.isActive()) {
        applyOrderEvent(core::orderflow::OrderEvent::Failed);
    }
    if (candidateFlow.isActive()) {
        applyCandidateEvent(core::orderflow::CandidateEvent::Failed);
    }
}

void OrderFlowImpl::onOrderFlowTerminal(core::orderflow::OrderFlowState state)
{
    stopAndDeleteOrderTimer();
    // 用户主动取消不是失败，只清理不计数。
    if (state == core::orderflow::OrderFlowFailed) {
        owner.netStatInc(ESUBMITFAILED);
    }
    owner.http().resetRefererUrl();
}

bool OrderFlowImpl::completeOrderSuccess()
{
    // 结束任务
    SessionData *sd = &this->sessionData;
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
    owner.events()->wxNotifyRequested(_("%1 %2 %3 %4 %5 %6 %7 %8 订单出票成功! 为避免订单超时取消，请您尽快完成支付")
                                       .arg(sd->submitTicketInfo.date, sd->submitTicketInfo.trainCode,
                                            sd->submitTicketInfo.fromStationName, sd->submitTicketInfo.toStationName,
                                            sd->submitTicketInfo.fromTime, sd->submitTicketInfo.toTime,
                                            sd->submitTicketInfo.travelTime, seatDesc));
    owner.events()->grabToggleRequested();
    if (config()->generalSetting.playMusic) {
        owner.events()->musicToggleRequested();
    }

    // 调用支付
    if (config()->paySetting.activePay) {
        owner.payClient->getMyPublicIp();
        owner.payClient->payCheckNew();
    } else {
        owner.http().resetRefererUrl();
    }
    return true;
}

void OrderFlowImpl::onCandidateFlowTerminal(core::orderflow::CandidateFlowState state)
{
    stopAndDeleteCandidateTimer();
    SessionData *sd = &this->sessionData;
    sd->candidateInfo.diffDateTrain.clear();
    sd->candidateInfo.submitSecretStr.clear();
    sd->candidateInfo.allSeatType.clear();
    if (state == core::orderflow::CandidateFlowFailed) {
        owner.netStatInc(ECANDIDATEFAILED);
    }
    owner.http().resetRefererUrl();
}

void OrderFlowImpl::candidateEntry(const struct CandidateDateInfo &dInfo)
{
    // Cancelled → Begin/Resume 在状态机表里是合法边，白名单不能比状态机更严。
    if (candidateFlow.state() != CandidateFlowIdle &&
        candidateFlow.state() != CandidateFlowFailed &&
        candidateFlow.state() != CandidateFlowSucceeded &&
        candidateFlow.state() != CandidateFlowWaitingDiffDate &&
        candidateFlow.state() != CandidateFlowCancelled) {
        return;
    }
    SessionData *sd = &this->sessionData;

    // 新一轮候补同样换代次：上一轮排队查询的迟到回包不能推进本轮。
    ++m_flowEpoch;
    // 每次进入候补流程都从干净的上下文开始，避免上一轮的 reserve_no 残留。
    candidateContext.clear();

    if (sd->candidateInfo.diffDateTrain.isEmpty()) {
        // 只要有一趟车有席别就能候补；第一趟没票不代表整条日期没戏。
        const bool anySeatType = std::any_of(dInfo.train.begin(), dInfo.train.end(),
                                             [](const CandidateTrainInfo &train) {
                                                 return !train.seatType.isEmpty();
                                             });
        if (!anySeatType) {
            return;
        }
        candidateContext.setValue(flowkeys::kCandidateDate, QVariant::fromValue(dInfo));
        applyCandidateEvent(core::orderflow::CandidateEvent::Begin);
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
        applyCandidateEvent(core::orderflow::CandidateEvent::Resume);
    }
}

bool OrderFlowImpl::prepareCandidateSuccess(const QString &reserve_no)
{
    // 成功信息先放进上下文，等 Completed 事件落到 Succeeded 时由边上的动作取用。
    if (reserve_no.isEmpty()) {
        return false;
    }
    candidateContext.setValue(flowkeys::kReserveNo, reserve_no);
    return true;
}

bool OrderFlowImpl::completeExistingCandidateSuccess()
{
    owner.events()->grabToggleRequested();
    return true;
}

bool OrderFlowImpl::completeCandidateSuccess()
{
    const QString reserve_no = candidateContext.value<QString>(flowkeys::kReserveNo);
    SessionData *sd = &this->sessionData;
    QString msg;
    if (config()->paySetting.activePay) {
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
    owner.events()->wxNotifyRequested(msg);

    if (config()->candidateSetting.onlyCandidate) {
        owner.events()->grabToggleRequested();
        if (config()->generalSetting.playMusic) {
            owner.events()->musicToggleRequested();
        }
    } else {
        // 与 replies 里同理：退出候补模式的界面状态归界面线程。
        owner.events()->candidateDialogCloseRequested();
    }
    // 支付
    if (config()->paySetting.activePay) {
        owner.payClient->getMyPublicIp();
        owner.payClient->cpayOrderInit();
    } else {
        owner.http().resetRefererUrl();
    }
    return true;
}

const QVector<QChar> &OrderFlowImpl::allSeatTypes() const
{
    return sessionData.candidateInfo.allSeatType;
}

void OrderFlowImpl::addCandidateSeatType(QChar code)
{
    QVector<QChar> &codes = sessionData.candidateInfo.allSeatType;
    if (!codes.contains(code)) {
        codes.append(code);
    }
}
