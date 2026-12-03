#include "net/orderflow/orderflowimpl.h"
#include "net/httptransport.h"
#include "net/iloginservice.h"
#include "net/iqueryservice.h"
#include "net/ipayservice.h"
#include "net/queryprotocolstate.h"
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
#include <memory>

using namespace core::orderflow;


OrderFlowImpl::OrderFlowImpl(HttpTransport &http, NetEvents &events, core::LogBus &log,
                             SessionData &session, net::QueryProtocolState &state,
                             ILoginService &login, IQueryService &query, IPayService &pay)
    : net::ProtocolClient(http, events, log),
      sessionData(session),
      m_state(state),
      m_login(login),
      m_query(query),
      m_pay(pay),
      m_orderStrategy(QStringLiteral("购票"), this),
      m_candidateStrategy(QStringLiteral("候补"), this)
{
    // 状态读取器由状态机提供：策略对象只做比较与告警，调用点不再写死
    // isOrderFlow(...) / isCandidateFlow(...) 两套硬编码守卫。
    m_orderStrategy.setStateProvider(
        [this]() { return static_cast<int>(orderFlow.state()); });
    m_candidateStrategy.setStateProvider(
        [this]() { return static_cast<int>(candidateFlow.state()); });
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
    m_orderStrategy.stopRetry();
    m_candidateStrategy.stopRetry();
    // 轮询与重试计时器由各自的 FlowStrategy 在析构时收口。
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
    // 注册时同时写出触发事件：同一个目标状态可能由不同事件到达（Idle 的 Begin 与
    // Succeeded 的重入 Begin 都落到 CheckingUser，候补的 Begin 与 Resume 分别落到
    // CheckingFace / Confirming），只按状态对注册会让两种语义共用一个实现。
    // 用带事件的重载而不是便捷重载，是为了让「这条边由哪个事件触发」在代码里可读，
    // 也让转移表改动后这里立刻编译/启动期报错，而不是运行期静默失效。
    using core::orderflow::CandidateEvent;
    using core::orderflow::CandidateFlowState;
    using core::orderflow::OrderEvent;
    using core::orderflow::OrderFlowState;

    auto onOrder = [this](OrderFlowState from, OrderEvent event, OrderFlowState to,
                          const core::orderflow::OrderFlow::Action &action) {
        if (!orderFlow.setAction(from, event, to, action)) {
            qWarning() << "订单状态机动作注册失败" << static_cast<int>(from) << "-"
                       << static_cast<int>(event) << "-> " << static_cast<int>(to);
        }
    };
    auto onCandidate = [this](CandidateFlowState from, CandidateEvent event,
                              CandidateFlowState to,
                              const core::orderflow::CandidateFlow::Action &action) {
        if (!candidateFlow.setAction(from, event, to, action)) {
            qWarning() << "候补状态机动作注册失败" << static_cast<int>(from) << "-"
                       << static_cast<int>(event) << "-> " << static_cast<int>(to);
        }
    };

    // 四个入口状态（Idle 与三个终态）都靠 Begin 重新开始一轮下单。
    const OrderFlowState orderEntryStates[] = {
        OrderFlowIdle, OrderFlowSucceeded, OrderFlowFailed, OrderFlowCancelled
    };
    for (OrderFlowState state : orderEntryStates) {
        onOrder(state, OrderEvent::Begin, OrderFlowCheckingUser,
                [this](core::orderflow::FlowContext &) { return requestCheckUser(); });
    }
    onOrder(OrderFlowCheckingUser, OrderEvent::Succeeded, OrderFlowSubmitting,
            [this](core::orderflow::FlowContext &) { return submitOrderRequest(); });
    onOrder(OrderFlowSubmitting, OrderEvent::Succeeded, OrderFlowInitializing,
            [this](core::orderflow::FlowContext &) { return initDc(); });
    onOrder(OrderFlowInitializing, OrderEvent::Succeeded, OrderFlowCheckingOrder,
            [this](core::orderflow::FlowContext &) { return checkOrderInfo(); });
    onOrder(OrderFlowCheckingOrder, OrderEvent::Succeeded, OrderFlowCheckingQueue,
            [this](core::orderflow::FlowContext &) { return getQueueCount(); });
    onOrder(OrderFlowCheckingOrder, OrderEvent::ReadyToConfirm, OrderFlowConfirming,
            [this](core::orderflow::FlowContext &) { return confirmSingle(); });
    onOrder(OrderFlowCheckingQueue, OrderEvent::Succeeded, OrderFlowConfirming,
            [this](core::orderflow::FlowContext &) { return confirmSingleForQueue(); });
    onOrder(OrderFlowConfirming, OrderEvent::Succeeded, OrderFlowWaitingQueue,
            [this](core::orderflow::FlowContext &) { return startOrderWaitingQueue(); });
    onOrder(OrderFlowConfirming, OrderEvent::Completed, OrderFlowSucceeded,
            [this](core::orderflow::FlowContext &) { return completeOrderSuccess(); });
    onOrder(OrderFlowWaitingQueue, OrderEvent::Succeeded, OrderFlowCheckingResult,
            [this](core::orderflow::FlowContext &) { return requestOrderResult(); });
    onOrder(OrderFlowCheckingResult, OrderEvent::Completed, OrderFlowSucceeded,
            [this](core::orderflow::FlowContext &) { return completeOrderSuccess(); });

    // 瞬时失败的自环动作：只重发当前步骤，不改变状态。Submitting/Confirming 没有
    // Retry 边——那两步已经把数据写到服务端，超时重发可能重复下单。
    onOrder(OrderFlowCheckingUser, OrderEvent::Retry, OrderFlowCheckingUser,
            [this](core::orderflow::FlowContext &) { return requestCheckUser(); });
    onOrder(OrderFlowInitializing, OrderEvent::Retry, OrderFlowInitializing,
            [this](core::orderflow::FlowContext &) { return initDc(); });
    onOrder(OrderFlowCheckingOrder, OrderEvent::Retry, OrderFlowCheckingOrder,
            [this](core::orderflow::FlowContext &) { return checkOrderInfo(); });
    onOrder(OrderFlowCheckingQueue, OrderEvent::Retry, OrderFlowCheckingQueue,
            [this](core::orderflow::FlowContext &) { return getQueueCount(); });
    onOrder(OrderFlowWaitingQueue, OrderEvent::Retry, OrderFlowWaitingQueue,
            [this](core::orderflow::FlowContext &) {
                queryOderWaitTime();
                return true;
            });
    onOrder(OrderFlowCheckingResult, OrderEvent::Retry, OrderFlowCheckingResult,
            [this](core::orderflow::FlowContext &) { return requestOrderResult(); });

    // 候补：四个入口状态用 Begin 进校验、用 Resume 直接进确认；
    // WaitingDiffDate 再开一轮用 Begin 回到校验（它是唯一既非入口也非终态、
    // 又能重新 Begin 的状态）。
    const CandidateFlowState candidateEntryStates[] = {
        CandidateFlowIdle, CandidateFlowSucceeded, CandidateFlowFailed,
        CandidateFlowCancelled
    };
    onCandidate(CandidateFlowWaitingDiffDate, CandidateEvent::Begin, CandidateFlowCheckingFace,
                [this](core::orderflow::FlowContext &) { return chechFace(); });
    for (CandidateFlowState state : candidateEntryStates) {
        onCandidate(state, CandidateEvent::Begin, CandidateFlowCheckingFace,
                    [this](core::orderflow::FlowContext &) { return chechFace(); });
        onCandidate(state, CandidateEvent::Resume, CandidateFlowConfirming,
                    [this](core::orderflow::FlowContext &) { return confirmHB(); });
    }
    onCandidate(CandidateFlowCheckingFace, CandidateEvent::Succeeded, CandidateFlowSubmitting,
                [this](core::orderflow::FlowContext &) { return submitCandidateOrderRequest(); });
    onCandidate(CandidateFlowCheckingFace, CandidateEvent::ExistingOrder, CandidateFlowSucceeded,
                [this](core::orderflow::FlowContext &) { return completeExistingCandidateSuccess(); });
    onCandidate(CandidateFlowSubmitting, CandidateEvent::Succeeded,
                CandidateFlowInitializingPassengers,
                [this](core::orderflow::FlowContext &) { return passengerInitApi(); });
    onCandidate(CandidateFlowInitializingPassengers, CandidateEvent::Succeeded,
                CandidateFlowCheckingQueue,
                [this](core::orderflow::FlowContext &) { return getCandidateQueueNum(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateEvent::Succeeded, CandidateFlowConfirming,
                [this](core::orderflow::FlowContext &) { return confirmHB(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateEvent::DiffDateRequired,
                CandidateFlowWaitingDiffDate,
                [this](core::orderflow::FlowContext &) { return startCandidateDiffDateQueries(); });
    onCandidate(CandidateFlowWaitingDiffDate, CandidateEvent::Succeeded, CandidateFlowConfirming,
                [this](core::orderflow::FlowContext &) { return confirmHB(); });
    onCandidate(CandidateFlowConfirming, CandidateEvent::Succeeded, CandidateFlowWaitingQueue,
                [this](core::orderflow::FlowContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateEvent::Retry, CandidateFlowWaitingQueue,
                [this](core::orderflow::FlowContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateEvent::Completed, CandidateFlowSucceeded,
                [this](core::orderflow::FlowContext &) { return completeCandidateSuccess(); });

    // 候补的瞬时失败自环：WaitingQueue 的 Retry 已有排队轮询动作，这里补上其余
    // 只读步骤；Submitting/Confirming/WaitingDiffDate 保持不可重试。
    onCandidate(CandidateFlowCheckingFace, CandidateEvent::Retry, CandidateFlowCheckingFace,
                [this](core::orderflow::FlowContext &) { return chechFace(); });
    onCandidate(CandidateFlowInitializingPassengers, CandidateEvent::Retry,
                CandidateFlowInitializingPassengers,
                [this](core::orderflow::FlowContext &) { return passengerInitApi(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateEvent::Retry, CandidateFlowCheckingQueue,
                [this](core::orderflow::FlowContext &) { return getCandidateQueueNum(); });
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

const core::orderflow::SubmitCommand &OrderFlowImpl::orderCommand() const
{
    // 没有快照时返回空对象：候选流程或订单尚未启动时订单请求不会被调用，
    // 这里只保证不会读到上一轮流程遗留的共享草稿。
    static const core::orderflow::SubmitCommand empty;
    return orderContext.submitCommand ? *orderContext.submitCommand : empty;
}

const SubmitTicketDraft &OrderFlowImpl::orderDraft() const
{
    return orderCommand().draft;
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
        logMessage(_("%1流程忽略了事件 %2：当前状态没有对应转移").arg(domain).arg(event));
        return;
    }
    if (result == core::orderflow::DispatchResult::ActionFailedTerminated) {
        logMessage(_("%1流程的事件 %2 执行动作失败，流程已按失败收尾").arg(domain).arg(event));
    } else {
        logMessage(_("%1流程的事件 %2 执行动作失败，当前状态没有失败出口，流程状态未变")
                             .arg(domain).arg(event));
    }
}

OrderFlowImpl::CheckDecision OrderFlowImpl::classifyCheckFailure(
    core::orderflow::FlowStrategy &strategy, core::orderflow::FlowContext &context,
    const core::ReplyResult &check, const char *stageKey, bool retryable,
    const QString &stageName, std::function<void()> retryAction)
{
    if (check.isOk()) {
        return CheckDecision::Proceed;
    }
    const QString category = QString::fromLatin1(core::failureCategoryName(check.category));
    logMessage(_("%1步骤[%2]失败：%3 / %4%5")
                   .arg(strategy.domain(), stageName,
                        QString::fromLatin1(core::replyKindName(check.kind)),
                        category,
                        check.detail.isEmpty() ? QString() : _("（%1）").arg(check.detail)));

    // 重定向只是"本次响应不算数"，不是失败；最终响应会回到同一个 handler。
    if (check.isRedirect()) {
        return CheckDecision::Defer;
    }
    if (!check.isRetryable()) {
        return CheckDecision::Fail;
    }
    if (!retryable) {
        // 提交/确认/整批重查已经把数据写到服务端：超时可能是"请求成功但回包丢了"，
        // 盲目重发会重复下单，只能终止并提示去官网核对。能否重试由状态机的
        // Retry 出边决定，不再是调用点传进来的布尔参数。
        logMessage(_("%1步骤[%2]有副作用，瞬时失败后不自动重试，请到12306核对订单状态")
                       .arg(strategy.domain(), stageName));
        return CheckDecision::Fail;
    }
    if (!strategy.consumeRetryBudget(context, stageKey)) {
        logMessage(_("%1步骤[%2]瞬时失败已重试 %3 次，停止本轮流程")
                       .arg(strategy.domain(), stageName)
                       .arg(strategy.retryPolicy().maxAttempts));
        return CheckDecision::Fail;
    }
    const int attempt = strategy.currentAttempt(context, stageKey);
    strategy.scheduleRetry(strategy.retryPolicy().delayMs(attempt), std::move(retryAction));
    return CheckDecision::Defer;
}

std::optional<core::orderflow::OrderEvent> OrderFlowImpl::handleOrderCheck(
    const core::ReplyResult &check, const char *stageKey, const QString &stageName)
{
    const CheckDecision decision = classifyCheckFailure(
        m_orderStrategy, orderContext, check, stageKey, orderFlow.canRetry(), stageName,
        [this]() { applyOrderEvent(core::orderflow::OrderEvent::Retry); });
    switch (decision) {
    case CheckDecision::Proceed:
        return std::nullopt;
    case CheckDecision::Defer:
        return core::orderflow::OrderEvent::None;
    case CheckDecision::Fail:
        return core::orderflow::OrderEvent::Failed;
    }
    return core::orderflow::OrderEvent::Failed;
}

std::optional<core::orderflow::CandidateEvent> OrderFlowImpl::handleCandidateCheck(
    const core::ReplyResult &check, const char *stageKey, const QString &stageName)
{
    const CheckDecision decision = classifyCheckFailure(
        m_candidateStrategy, candidateContext, check, stageKey, candidateFlow.canRetry(),
        stageName,
        [this]() { applyCandidateEvent(core::orderflow::CandidateEvent::Retry); });
    switch (decision) {
    case CheckDecision::Proceed:
        return std::nullopt;
    case CheckDecision::Defer:
        return core::orderflow::CandidateEvent::None;
    case CheckDecision::Fail:
        return core::orderflow::CandidateEvent::Failed;
    }
    return core::orderflow::CandidateEvent::Failed;
}

std::function<void(QNetworkReply *)> OrderFlowImpl::orderReply(std::function<void(QNetworkReply *)> handler)
{
    // 代次与丢弃逻辑都属于订单自己的策略对象；候补换代次不会误伤这里。
    return m_orderStrategy.wrapReply<QNetworkReply>(std::move(handler));
}

std::function<void(QNetworkReply *)> OrderFlowImpl::candidateReply(std::function<void(QNetworkReply *)> handler)
{
    return m_candidateStrategy.wrapReply<QNetworkReply>(std::move(handler));
}

void OrderFlowImpl::stopTicketFlows()
{
    stopAll();
}

void OrderFlowImpl::stopAll()
{
    if (orderFlow.isActive()) {
        applyOrderEvent(core::orderflow::OrderEvent::Cancelled);
    }
    if (candidateFlow.isActive()) {
        applyCandidateEvent(core::orderflow::CandidateEvent::Cancelled);
    }
    m_orderStrategy.stopPollTimer();
    m_candidateStrategy.stopPollTimer();
    m_orderStrategy.stopRetry();
    m_candidateStrategy.stopRetry();
    // 取消只把活动状态带到 Cancelled，终态（Succeeded/Failed）不会自己回 Idle，
    // 所以停止任务后统一复位，下一轮抢票从干净状态开始。
    resetFlows();
    // 「取消全部」是唯一会同时作废两条流程在途回包的地方：单条流程的启动
    // 只推进自己的代次，不能靠代次间接取消对方。整个停止在同一次调用里同步
    // 完成，期间没有回包能插进来。
    // 停止全部：依次作废两条流程各自的代次，不再有共享容器。
    m_orderStrategy.invalidateEpoch();
    m_candidateStrategy.invalidateEpoch();
}

void OrderFlowImpl::submitFromQuery(const SubmitTicketDraft &draft, QChar seatType,
                                    const QString &seats, int bedLow, int bedMiddle, int bedHigh)
{
    // 本方法只在网络线程执行（界面通过 NetworkExecutor::post 投递）。检查 isBusy 与
    // 冻结快照在同一次调用里完成，期间没有别的命令能插进来：这正是修复的核心。
    // 界面线程上的 isBusy() 只是预筛，不能作为并发判断依据。
    const auto command = core::orderflow::freezeSubmitCommand(
        [this]() { return isBusy(); }, draft, seatType, seats, bedLow, bedMiddle, bedHigh);
    if (!command) {
        // 订单/候补正在跑：整条丢弃。既不覆盖在途草稿，也不再派发第二次 Begin
        // （CheckingUser 没有 Begin 边，第二次 Begin 会被状态机拒绝并让流程卡死）。
        logMessage(_("订单流程进行中，本次查询结果不提交"));
        return;
    }

    // 一轮下单开始：身份与令牌放进上下文，后面的动作都从这里取。
    // 只推进订单代次，让上一轮（可能以 Succeeded 结束、没经过 stopAll）的迟到回包
    // 失效；候补流程的在途请求不受影响。
    m_orderStrategy.beginEpoch();
    orderContext.clear();
    orderContext.sessionId = sessionData.getUamtk();
    // 令牌不再从共享 SessionData 取：它是本轮 initDc 回包的产物，写进
    // orderContext.submitRuntime，下一轮 Begin 的 clear() 会整体作废。
    orderContext.token.clear();
    // 冻结：提交请求只读这一份，查询结果再回来也改不到它。
    orderContext.submitCommand =
        std::make_shared<const core::orderflow::SubmitCommand>(*command);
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
    m_orderStrategy.stopPollTimer();
    m_orderStrategy.stopRetry();
    // 用户主动取消不是失败，只清理不计数。
    if (state == core::orderflow::OrderFlowFailed) {
        netStatInc(ESUBMITFAILED);
    }
    http().resetRefererUrl();
}

bool OrderFlowImpl::completeOrderSuccess()
{
    // 结束任务
    sendMail();
    QString seatDesc;
    for (const auto &seat : orderDraft().submitSeatType) {
        if (!seatDesc.isEmpty()) {
            seatDesc.append(_("、"));
        }
        seatDesc.append(seatTypeCodeToName(seat.second));
    }
    if (seatDesc.isEmpty()) {
        seatDesc = _("未知席别");
    }
    events().wxNotifyRequested(_("%1 %2 %3 %4 %5 %6 %7 %8 订单出票成功! 为避免订单超时取消，请您尽快完成支付")
                                       .arg(orderDraft().date, orderDraft().trainCode,
                                            orderDraft().fromStationName, orderDraft().toStationName,
                                            orderDraft().fromTime, orderDraft().toTime,
                                            orderDraft().travelTime, seatDesc));
    events().grabToggleRequested();
    if (config()->generalSetting.playMusic) {
        events().musicToggleRequested();
    }

    // 调用支付
    if (config()->paySetting.activePay) {
        m_pay.getMyPublicIp();
        m_pay.payCheckNew();
    } else {
        http().resetRefererUrl();
    }
    return true;
}

void OrderFlowImpl::onCandidateFlowTerminal(core::orderflow::CandidateFlowState state)
{
    m_candidateStrategy.stopPollTimer();
    m_candidateStrategy.stopRetry();
    candidateContext.clearCandidate();
    if (state == core::orderflow::CandidateFlowFailed) {
        netStatInc(ECANDIDATEFAILED);
    }
    http().resetRefererUrl();
}

void OrderFlowImpl::candidateEntry(const struct CandidateDateInfo &dInfo)
{
    // 候选入口同样由查询结果驱动，也只在网络线程执行。订单流程在跑时整条丢弃：
    // 即便不丢弃，这里也只推进候补自己的代次，不会再像单一 m_flowEpoch 那样把
    // 在途订单回包全部作废。候选流程自身的 WaitingDiffDate 重试不受影响。
    if (orderFlow.isActive()) {
        logMessage(_("订单流程进行中，本次查询结果不进入候补"));
        return;
    }
    // 入口白名单交给状态机自己：转移表里有 Begin 或 Resume 出边的状态才允许进入。
    // 表增删边时这里自动跟随，不再有一份手工维护的状态列表（WaitingDiffDate
    // 只有 Begin、四个入口态两条边都有，用「或」正好覆盖）。
    if (!candidateFlow.canBegin() && !candidateFlow.canResume()) {
        return;
    }

    // 只推进候补代次：上一轮排队查询的迟到回包不能推进本轮；订单代次不动，
    // 在途订单的轮询回包照常受理。这才是两条流程各自一个 generation 的模型。
    m_candidateStrategy.beginEpoch();
    // 每次进入候补流程都从干净的上下文开始，避免上一轮的 reserve_no 残留。
    candidateContext.clear();

    if (candidateContext.candidateInfo.diffDateTrain.isEmpty()) {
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
        for (auto &d : candidateContext.candidateInfo.diffDateTrain) {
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
    events().grabToggleRequested();
    return true;
}

bool OrderFlowImpl::completeCandidateSuccess()
{
    const QString reserve_no = candidateContext.value<QString>(flowkeys::kReserveNo);
    QString msg;
    if (config()->paySetting.activePay) {
        msg = _("候补订单提交成功，候补订单号：%1").arg(reserve_no);
    } else {
        msg = _("候补订单提交成功，候补订单号：%1，为避免订单超时取消，请您尽快完成支付").arg(reserve_no);
    }

    logMessage(msg);
    // htmlHref.lineUpPayConfirm
    // 结束任务
    sendCandidateMail();
    candidateContext.clearCandidate();
    events().wxNotifyRequested(msg);

    if (config()->candidateSetting.onlyCandidate) {
        events().grabToggleRequested();
        if (config()->generalSetting.playMusic) {
            events().musicToggleRequested();
        }
    } else {
        // 与 replies 里同理：退出候补模式的界面状态归界面线程。
        events().candidateDialogCloseRequested();
    }
    // 支付
    if (config()->paySetting.activePay) {
        m_pay.getMyPublicIp();
        m_pay.cpayOrderInit();
    } else {
        http().resetRefererUrl();
    }
    return true;
}

const QVector<QChar> &OrderFlowImpl::allSeatTypes() const
{
    return candidateContext.candidateInfo.allSeatType;
}

void OrderFlowImpl::addCandidateSeatType(QChar code)
{
    QVector<QChar> &codes = candidateContext.candidateInfo.allSeatType;
    if (!codes.contains(code)) {
        codes.append(code);
    }
}
