#include "net/orderflow/orderflowcontroller.h"

#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/selection/analysis.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/orderflow/qt_flow_timer.h"
#include "net/query/queryprotocolstate.h"
#include "net/transport/httptransport.h"

#include <QDateTime>
#include <QDebug>

#include <memory>
#include "core/domain/seat_type_catalog.h"

using namespace core::orderflow;

OrderFlowController::OrderFlowController(HttpTransport &http, NetMetrics &metrics,
                                         core::LogBus &log, SessionData &session,
                                         net::QueryProtocolState &state, ILoginService &login,
                                         IQueryService &query, IPayService &pay)
    : FlowController(http, metrics, log, session, state, login, query, pay),
      m_strategy(QStringLiteral("购票"), [this]() -> std::unique_ptr<core::orderflow::FlowTimer> {
          return std::make_unique<net::orderflow::QtFlowTimer>(this);
      })
{
    // 状态读取器由状态机提供：策略对象只做比较与告警，调用点不再写死
    // isOrderFlow(...) 这种硬编码守卫。
    m_strategy.setStateProvider([this]() { return static_cast<int>(m_flow.state()); });
    configureMachine();
}

OrderFlowController::~OrderFlowController()
{
    m_strategy.stopRetry();
    // 轮询与重试计时器由策略对象在析构时收口。
}

void OrderFlowController::configureMachine()
{
    // 失败/取消清理挂在这里：进入终态时状态机调用一次，
    // 各 reply 处理函数只负责返回 Failed 事件。
    m_flow.setTerminalHandler(
        [this](core::orderflow::OrderFlowState state, core::FailureCategory category) {
            onTerminal(state, category);
        });

    // 状态机自己决定下一步；这里只给已有的边挂动作，动作只报告这一步成功或失败。
    // 注册时同时写出触发事件：同一个目标状态可能由不同事件到达（Idle 的 Begin 与
    // Succeeded 的重入 Begin 都落到 CheckingUser），只按状态对注册会让两种语义共用一个实现。
    using core::orderflow::OrderEvent;
    using core::orderflow::OrderFlowState;

    auto onOrder = [this](OrderFlowState from, OrderEvent event, OrderFlowState to,
                          const core::orderflow::OrderFlow::Action &action) {
        if (!m_flow.setAction(from, event, to, action)) {
            logMessage(core::logLine() << "订单状态机动作注册失败"
                                      << static_cast<int>(from) << "-"
                                      << static_cast<int>(event) << "-> " << static_cast<int>(to));
        }
    };

    // 四个入口状态（Idle 与三个终态）都靠 Begin 重新开始一轮下单。
    const OrderFlowState orderEntryStates[] = {
        OrderFlowIdle, OrderFlowSucceeded, OrderFlowFailed, OrderFlowCancelled
    };
    for (OrderFlowState state : orderEntryStates) {
        onOrder(state, OrderEvent::Begin, OrderFlowCheckingUser,
                [this](core::orderflow::OrderContext &) { return requestCheckUser(); });
        // 快速提交入口：跳过登录校验直接提交订单（grabSetting.fastSubmit）。
        onOrder(state, OrderEvent::FastBegin, OrderFlowSubmitting,
                [this](core::orderflow::OrderContext &) { return submitOrderRequest(); });
    }
    onOrder(OrderFlowCheckingUser, OrderEvent::Succeeded, OrderFlowSubmitting,
            [this](core::orderflow::OrderContext &) { return submitOrderRequest(); });
    onOrder(OrderFlowSubmitting, OrderEvent::Succeeded, OrderFlowInitializing,
            [this](core::orderflow::OrderContext &) { return initDc(); });
    onOrder(OrderFlowInitializing, OrderEvent::Succeeded, OrderFlowCheckingOrder,
            [this](core::orderflow::OrderContext &) { return checkOrderInfo(); });
    onOrder(OrderFlowCheckingOrder, OrderEvent::Succeeded, OrderFlowCheckingQueue,
            [this](core::orderflow::OrderContext &) { return getQueueCount(); });
    onOrder(OrderFlowCheckingOrder, OrderEvent::ReadyToConfirm, OrderFlowConfirming,
            [this](core::orderflow::OrderContext &) {
        // 按 initDc 回包的 isAsync 选择确认接口：异步排队走 confirmSingleForQueue，
        // 同步直出走 confirmSingle。快速提交跳过 getQueueCount 后复用本边，
        // 因此既省掉排队查询，又不会把排队订单误发到同步确认接口。
        return m_context.submitRuntime.isAsync ? confirmSingleForQueue()
                                               : confirmSingle();
    });
    onOrder(OrderFlowCheckingQueue, OrderEvent::Succeeded, OrderFlowConfirming,
            [this](core::orderflow::OrderContext &) { return confirmSingleForQueue(); });
    onOrder(OrderFlowConfirming, OrderEvent::Succeeded, OrderFlowWaitingQueue,
            [this](core::orderflow::OrderContext &) { return startOrderWaitingQueue(); });
    onOrder(OrderFlowConfirming, OrderEvent::Completed, OrderFlowSucceeded,
            [this](core::orderflow::OrderContext &) { return completeOrderSuccess(); });
    onOrder(OrderFlowWaitingQueue, OrderEvent::Succeeded, OrderFlowCheckingResult,
            [this](core::orderflow::OrderContext &) { return requestOrderResult(); });
    onOrder(OrderFlowWaitingQueue, OrderEvent::Completed, OrderFlowSucceeded,
            [this](core::orderflow::OrderContext &) { return completeOrderSuccess(); });
    onOrder(OrderFlowCheckingResult, OrderEvent::Completed, OrderFlowSucceeded,
            [this](core::orderflow::OrderContext &) { return completeOrderSuccess(); });

    // 瞬时失败的自环动作：只重发当前步骤，不改变状态。Submitting/Confirming 没有
    // Retry 边——那两步已经把数据写到服务端，超时重发可能重复下单。
    onOrder(OrderFlowCheckingUser, OrderEvent::Retry, OrderFlowCheckingUser,
            [this](core::orderflow::OrderContext &) { return requestCheckUser(); });
    onOrder(OrderFlowInitializing, OrderEvent::Retry, OrderFlowInitializing,
            [this](core::orderflow::OrderContext &) { return initDc(); });
    onOrder(OrderFlowCheckingOrder, OrderEvent::Retry, OrderFlowCheckingOrder,
            [this](core::orderflow::OrderContext &) { return checkOrderInfo(); });
    onOrder(OrderFlowCheckingQueue, OrderEvent::Retry, OrderFlowCheckingQueue,
            [this](core::orderflow::OrderContext &) { return getQueueCount(); });
    onOrder(OrderFlowWaitingQueue, OrderEvent::Retry, OrderFlowWaitingQueue,
            [this](core::orderflow::OrderContext &) {
                queryOderWaitTime();
                return true;
            });
    onOrder(OrderFlowCheckingResult, OrderEvent::Retry, OrderFlowCheckingResult,
            [this](core::orderflow::OrderContext &) { return requestOrderResult(); });
}

void OrderFlowController::start(const core::orderflow::SubmitCommand &command)
{
    // 只推进订单代次，让上一轮（可能以 Succeeded 结束、没经过 stopAll）的迟到回包
    // 失效；候补流程的在途请求不受影响。
    m_strategy.beginEpoch();
    m_context.clear();
    // 令牌不再从共享 SessionData 取：它是本轮 initDc 回包的产物，写进
    // m_context.submitRuntime，下一轮 Begin 的 clear() 会整体作废。
    // 冻结：提交请求只读这一份，查询结果再回来也改不到它。
    m_context.submitCommand = std::make_shared<const core::orderflow::SubmitCommand>(command);
    applyEvent(core::orderflow::OrderEvent::Begin);
}

void OrderFlowController::cancel()
{
    if (!m_flow.isActive()) {
        return;
    }
    // 取消不是失败：状态机在终态钩子里把类别按「取消」处理，这里不用再清一遍。
    applyEvent(core::orderflow::OrderEvent::Cancelled);
}

void OrderFlowController::failIfActive()
{
    // 清理由状态机的终态钩子统一做，这里只负责把还活着的流程推到 Failed。
    // 已经在终态的一侧不再派发，避免迟到的错误把同一轮清理做第二遍。
    if (!m_flow.isActive()) {
        return;
    }
    // 这条路径的来源是登录态失效，失败原因写清楚，界面拿到的终态事实才有用。
    recordFailure(m_context, core::FailureCategory::SessionExpired, _("登录态失效"));
    applyEvent(core::orderflow::OrderEvent::Failed);
}

void OrderFlowController::stopAndReset()
{
    m_strategy.stopPollTimer();
    m_strategy.stopRetry();
    // 取消只把活动状态带到 Cancelled，终态（Succeeded/Failed）不会自己回 Idle，
    // 所以停止任务后统一复位，下一轮抢票从干净状态开始。
    m_flow.reset();
    // 换代次：作废本流程在途的回包。
    m_strategy.invalidateEpoch();
    // 停止/注销时清空上下文，尤其 REPEAT_SUBMIT_TOKEN 等服务端令牌——
    // 否则账号 A 的令牌会残留到账号 B 登录后发出的 getPassengerInfo 请求里。
    m_context.clear();
    endRound();
}

core::orderflow::DispatchResult OrderFlowController::applyEvent(core::orderflow::OrderEvent event)
{
    if (event == core::orderflow::OrderEvent::Begin && !m_flow.isActive()) {
        m_context.config = configSnapshot();
        // 新一轮：轮次内暂存整体换一份，上一轮的排队/选座数据不会漏进来。
        m_round = std::make_unique<core::orderflow::OrderRoundState>();
        // 快速提交：按本轮冻结的配置分流到 FastBegin 入口，跳过 checkUser。
        // 配置快照刚冻结，这里读它保证整轮语义一致（中途改配置不影响本轮）。
        if (m_context.config->grabSetting.fastSubmit) {
            logMessage(_("快速提交：跳过登录校验，直接提交订单"));
            event = core::orderflow::OrderEvent::FastBegin;
        }
    }
    const core::orderflow::DispatchResult result = m_flow.dispatch(event, m_context);
    reportDispatchResult(_("购票"), static_cast<int>(event),
                         event == core::orderflow::OrderEvent::None, result);
    return result;
}

std::optional<core::orderflow::OrderEvent> OrderFlowController::handleOrderCheck(
    const core::ReplyResult &check, const char *stageKey, const QString &stageName)
{
    const CheckDecision decision = classifyCheckFailure(
        m_strategy, m_context, check, stageKey, m_flow.canRetry(), stageName,
        [this]() { applyEvent(core::orderflow::OrderEvent::Retry); });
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

net::ProtocolClient::ConfigSnapshot OrderFlowController::config() const
{
    // 本流程自己的快照：候补在不在跑都与这里无关。
    return configFor(m_context);
}

const core::orderflow::SubmitCommand &OrderFlowController::orderCommand() const
{
    // 没有快照时返回空对象：候选流程或订单尚未启动时订单请求不会被调用，
    // 这里只保证不会读到上一轮流程遗留的共享草稿。
    static const core::orderflow::SubmitCommand empty;
    return m_context.submitCommand ? *m_context.submitCommand : empty;
}

const SubmitTicketDraft &OrderFlowController::orderDraft() const
{
    return orderCommand().draft;
}

core::orderflow::OrderRoundState &OrderFlowController::round()
{
    if (!m_round) {
        m_round = std::make_unique<core::orderflow::OrderRoundState>();
    }
    return *m_round;
}

const core::orderflow::OrderRoundState &OrderFlowController::currentRound() const
{
    // 没有活跃轮次时读到的永远是空值：上一轮的残留不会以「看起来像本轮」的形式出现。
    static const core::orderflow::OrderRoundState empty;
    return m_round ? *m_round.get() : empty;
}

void OrderFlowController::endRound()
{
    m_round.reset();
}

std::function<void(QNetworkReply *)> OrderFlowController::reply(
    std::function<void(QNetworkReply *)> handler)
{
    // 代次与丢弃逻辑都属于订单自己的策略对象；候补换代次不会误伤这里。
    return m_strategy.wrapReply<QNetworkReply>(std::move(handler));
}

void OrderFlowController::onTerminal(core::orderflow::OrderFlowState state,
                                     core::FailureCategory category)
{
    m_strategy.stopPollTimer();
    m_strategy.stopRetry();
    // 用户主动取消不是失败，只清理不计数。
    const bool failed = (state == core::orderflow::OrderFlowFailed);
    if (failed) {
        netStatInc(ESUBMITFAILED);
    }
    http().resetRefererUrl();

    // 终态事实只在这里产生一次：解析函数只返回事件，不再各自 emit 失败。
    // 失效场景：失败信号散落在各个回包解析里，其中两处甚至发生在「决定要不要
    // 重试」之前——界面先收到失败，流程却还在跑。
    core::orderflow::FlowTermination termination;
    termination.kind = core::orderflow::FlowKind::Order;
    termination.outcome = failed ? core::orderflow::FlowOutcome::Failed
                                 : core::orderflow::FlowOutcome::Cancelled;
    termination.category = failed ? category : core::FailureCategory::None;
    termination.detail = failed ? m_context.failureDetail : QString();
    if (failed && termination.detail.isEmpty()) {
        termination.detail = _("购票失败");
    }
    // 带上本轮冻结的配置快照，供 app 层用「本轮配置」而非实时配置决策。
    // 必须在 m_context.clear() 之前拷贝（clear 会 reset 掉 config）。
    termination.config = m_context.config;
    emit flowTerminated(termination);

    // 轮次内状态随终态销毁：下一轮读到的是一份全新的空暂存。
    // 终态后也清上下文（含 repeatSubmitToken），避免跨账号令牌残留；
    // termination 已复制出所需事实，这里清 m_context 不影响本次通知。
    m_context.clear();
    endRound();
}

bool OrderFlowController::completeOrderSuccess()
{
    // 只发布事实：文案、邮件 HTML 与本地化归 app 层 NotificationService。
    core::notify::TicketedNotice notice;
    notice.kind = core::notify::TicketedKind::Order;
    notice.issuedAt = QDateTime::currentDateTime();
    notice.trainCode = orderDraft().trainCode;
    notice.travelDate = orderDraft().date;
    notice.startStationName = orderDraft().startSTationName;
    notice.endStationName = orderDraft().endStationName;
    notice.fromStationName = orderDraft().fromStationName;
    notice.toStationName = orderDraft().toStationName;
    notice.fromTime = orderDraft().fromTime;
    notice.toTime = orderDraft().toTime;
    notice.travelTime = orderDraft().travelTime;
    for (const auto &seat : orderDraft().submitSeatType) {
        notice.passengers.append(seat.first);
        notice.seatCodes.append(seat.second);
    }
    // resultOrderForDcQueue 只作日志/对账旁路，不参与状态机与重试预算；
    // 必须在 endRound() 清空 waitOrderInfo 之前发出。
    if (!currentRound().waitOrderInfo[_("orderId")].toString().isEmpty()) {
        logOrderResultForDcQueue();
    }
    emit ticketedNoticeReady(notice);
    // 事实：订单成功。停抓票/放音乐由 app 层翻译成幂等动作。
    emit orderSucceeded();

    // 调用支付：只给支付域一个「订单成功」的事实，具体步骤由支付状态机决定。
    if (config()->paySetting.activePay) {
        m_pay.payAfterOrderSucceeded();
    } else {
        http().resetRefererUrl();
    }
    // 成功也是终态：这一轮的排队/选座/REPEAT_SUBMIT_TOKEN 到此为止，
    // 与失败/取消路径统一清 m_context，避免 orderRuntime() 继续暴露旧草稿与令牌。
    m_context.clear();
    endRound();
    return true;
}

void OrderFlowController::mayFrozenCurrentTrain(const QString &dispMsg)
{
    if (config()->grabSetting.autoFrozenTrain) {
        logMessage(dispMsg);
        const core::TrainIdentifyKey label = core::trainLabel(orderDraft().trainCode,
                                                              orderDraft().fromStationName,
                                                              orderDraft().toStationName);
        const int seconds = config()->grabSetting.frozenSeconds;
        m_state.addFrozenTrain(label, seconds);
        // 冻结集合变化必须用户可见，不能只留一条会被「只看错误」滤掉的 Info 日志。
        emit trainFrozen(core::trainKeyText(label), seconds);
    }
}

