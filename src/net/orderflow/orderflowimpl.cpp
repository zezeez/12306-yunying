#include "net/orderflow/orderflowimpl.h"
#include "net/payclient.h"
#include "core/domain/literals.h"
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


OrderFlowImpl::OrderFlowImpl(NetHelper &owner)
    : owner(owner),
      sessionData(owner.sessionData()),
      configData(AppConfig::instance().data()),
      frozenTrain(owner.frozenTrain),
      queryLeftTicketUrl(owner.queryLeftTicketUrl)
{
    configureOrderMachines();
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
        [this](app::OrderFlowState state) { onOrderFlowTerminal(state); });
    candidateFlow.setTerminalHandler(
        [this](app::CandidateFlowState state) { onCandidateFlowTerminal(state); });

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

app::DispatchResult OrderFlowImpl::applyOrderEvent(app::OrderEvent event)
{
    return orderFlow.dispatch(event, orderContext);
}

app::DispatchResult OrderFlowImpl::applyCandidateEvent(app::CandidateEvent event)
{
    return candidateFlow.dispatch(event, candidateContext);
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
        applyOrderEvent(app::OrderEvent::Cancelled);
    }
    if (candidateFlow.isActive()) {
        applyCandidateEvent(app::CandidateEvent::Cancelled);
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
    orderContext.clear();
    orderContext.sessionId = sessionData.getUamtk();
    orderContext.token = sessionData.submitTicketInfo.repeatSubmitToken;
    applyOrderEvent(app::OrderEvent::Begin);
}

void OrderFlowImpl::handleError()
{
    // 清理由状态机的终态钩子统一做，这里只负责把状态推到 Failed。
    applyOrderEvent(app::OrderEvent::Failed);
}

void OrderFlowImpl::onOrderFlowTerminal(app::OrderFlowState state)
{
    stopAndDeleteOrderTimer();
    // 用户主动取消不是失败，只清理不计数。
    if (state == app::OrderFlowFailed) {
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
    if (configData.generalSetting.playMusic) {
        owner.events()->musicToggleRequested();
    }

    // 调用支付
    if (configData.paySetting.activePay) {
        owner.pay()->getMyPublicIp();
        owner.pay()->payCheckNew();
    } else {
        owner.http().resetRefererUrl();
    }
    return true;
}

void OrderFlowImpl::onCandidateFlowTerminal(app::CandidateFlowState state)
{
    stopAndDeleteCandidateTimer();
    SessionData *sd = &this->sessionData;
    sd->candidateInfo.diffDateTrain.clear();
    sd->candidateInfo.submitSecretStr.clear();
    sd->candidateInfo.allSeatType.clear();
    if (state == app::CandidateFlowFailed) {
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
    owner.events()->grabToggleRequested();
    return true;
}

bool OrderFlowImpl::completeCandidateSuccess()
{
    const QString reserve_no = candidateContext.value<QString>(_("reserve_no"));
    SessionData *sd = &this->sessionData;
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
    owner.events()->wxNotifyRequested(msg);

    if (configData.candidateSetting.onlyCandidate) {
        owner.events()->grabToggleRequested();
        if (configData.generalSetting.playMusic) {
            owner.events()->musicToggleRequested();
        }
    } else {
        configData.candidateSetting.isCandidate = false;
        owner.events()->candidateDialogCloseRequested();
    }
    // 支付
    if (configData.paySetting.activePay) {
        owner.pay()->getMyPublicIp();
        owner.pay()->cpayOrderInit();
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
