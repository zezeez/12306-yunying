#ifndef NET_ORDERFLOW_ORDERFLOWCONTROLLER_H
#define NET_ORDERFLOW_ORDERFLOWCONTROLLER_H

#include "core/domain/submit_draft.h"
#include "core/notify/ticketed_notice.h"
#include "core/orderflow/orderflow.h"
#include "core/orderflow/round_state.h"
#include "core/orderflow/submit_command.h"
#include "net/orderflow/flowcontroller.h"

#include <functional>
#include <memory>
#include <optional>

class QNetworkReply;

// 订单这一条流程：状态机、策略、上下文、轮次暂存、请求与回包全在这里。
//
// 它不认识候补：候补的成员一个都不在这个类里。两条流程因此可以各自独立测试、
// 各自独立推理，订单轮次也读不到候补的累积数据——以前两者挤在一个上帝对象里，
// config() 还会因为「候补在跑」而改读另一份配置快照。
class OrderFlowController : public FlowController
{
    Q_OBJECT
public:
    OrderFlowController(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                        SessionData &session, net::QueryProtocolState &state,
                        ILoginService &login, IQueryService &query, IPayService &pay);
    ~OrderFlowController() override;

    // 状态机状态对外可查：原先 SessionData 里的 runStatus 是同一份信息的手工副本，
    // 现在统一从这里读。
    core::orderflow::OrderFlowState state() const { return m_flow.state(); }
    bool isActive() const { return m_flow.isActive(); }

    // 一轮下单开始：冻结草稿、选座与配置快照，然后派发 Begin。
    void start(const core::orderflow::SubmitCommand &command);
    // 用户取消这一条流程。
    void cancel();
    // 登录失效：把还活着的订单流程推到 Failed。
    void failIfActive();
    // 停止任务后复位：上一轮的终态不会自己离开 Idle。
    void reset() { m_flow.reset(); }
    // 「取消全部」里对本流程做的事：停计时器与重试排期、复位状态机、作废在途回包。
    void stopAndReset();
    // 本轮订单的服务端凭据：支付/查票要 token 时由组合根读这一份。
    const core::orderflow::SubmitRuntime &runtime() const { return m_context.submitRuntime; }

signals:
    void orderSucceeded();
    // 终态事实：订单这一条流程进入失败/取消终态时统一发一次。
    // 失败原因（类别 + 短说明）由状态机的终态钩子带出来，
    // 界面据此决定停不停抓票，不必再靠解析失败文案。
    // 失败只有这一个出口：以前还有一个 orderFailed(QString)，两处都在发，
    // 且其中两处发生在「决定要不要重试」之前，界面会先收到失败、流程还在跑。
    void flowTerminated(const core::orderflow::FlowTermination &termination);
    void ticketedNoticeReady(const core::notify::TicketedNotice &notice);
    void seatSelectionNotice(const QString &message);
    // M7：车次提交失败后被自动冻结时发布可见事实。
    void trainFrozen(const QString &trainLabel, int seconds);

private:
    void configureMachine();
    // 状态推进的唯一出口：dispatch 的返回值在这里被消费。
    core::orderflow::DispatchResult applyEvent(core::orderflow::OrderEvent event);
    // 把共用决策映射成订单状态机的事件类型。
    std::optional<core::orderflow::OrderEvent> handleOrderCheck(
        const core::ReplyResult &check, const char *stageKey, const QString &stageName);

    ProtocolClient::ConfigSnapshot config() const;
    const core::orderflow::SubmitCommand &orderCommand() const;
    const SubmitTicketDraft &orderDraft() const;
    // 本轮订单的暂存：随 Begin 创建、随终态销毁。
    // round() 供写入路径使用（没有活跃轮次时先建一份空的）；
    // currentRound() 供读取路径使用，读不到活跃轮次时只会拿到空值，
    // 不会凭空造出一轮来。
    core::orderflow::OrderRoundState &round();
    const core::orderflow::OrderRoundState &currentRound() const;
    void endRound();

    // 包裹回包：各自捕获发起时本流程的代次，停止或本流程重开后旧回包直接丢弃。
    std::function<void(QNetworkReply *)> reply(std::function<void(QNetworkReply *)> handler);

    // 终态清理钩子：状态机进入 Failed/Cancelled 时统一调用，
    // 各 reply 处理函数不再自己清理，也不再各自发失败信号。
    void onTerminal(core::orderflow::OrderFlowState state, core::FailureCategory category);
    bool completeOrderSuccess();
    void mayFrozenCurrentTrain(const QString &dispMsg);

    bool requestCheckUser();
    void checkUserReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processCheckUserReply(QNetworkReply *reply);
    bool initDc();
    void initDcReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processInitDcReply(QNetworkReply *reply);
    bool submitOrderRequest();
    void submitOrderRequestReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processSubmitOrderRequestReply(QNetworkReply *reply);
    bool checkOrderInfo();
    void checkOrderInfoReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processCheckOrderInfoReply(QNetworkReply *reply);
    bool getQueueCount();
    void getQueueCountReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processGetQueueCountReply(QNetworkReply *reply);
    QString getCommitSeatStr();
    QString getCommitBedStr();
    bool confirmSingle();
    void confirmSingleReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processConfirmSingleReply(QNetworkReply *reply);
    bool confirmSingleForQueue();
    void confirmSingleForQueueReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processConfirmSingleForQueueReply(QNetworkReply *reply);
    bool startOrderWaitingQueue();
    void queryOderWaitTime();
    void queryOderWaitTimeReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processQueryOrderWaitTimeReply(QNetworkReply *reply);
    bool requestOrderResult();
    // T7：仅用于日志/对账的 resultOrderForDcQueue 旁路请求，不回喂状态机。
    bool logOrderResultForDcQueue();
    void resultOrderForDcQueueReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processResultOrderForDcQueueReply(QNetworkReply *reply);

    // 每条流程一份策略对象：代次、重试预算/计时器、状态校验、回包包装都在里面。
    core::orderflow::FlowStrategy m_strategy;
    core::orderflow::OrderFlow m_flow;
    // 一轮流程的数据都放在上下文里，动作之间不再用成员传值。
    core::orderflow::OrderContext m_context;
    // 本轮订单的暂存：Begin 时创建，终态时销毁，上一轮的值不会漏进下一轮。
    std::unique_ptr<core::orderflow::OrderRoundState> m_round;
};

#endif // NET_ORDERFLOW_ORDERFLOWCONTROLLER_H
