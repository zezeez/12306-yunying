#ifndef NET_ORDERFLOW_ORDERFLOWIMPL_H
#define NET_ORDERFLOW_ORDERFLOWIMPL_H

#include "core/data/appconfig.h"
#include "core/net/http_reply.h"
#include "core/orderflow/flow_strategy.h"
#include "core/orderflow/submit_command.h"
#include "net/orderflow/iorderflowservice.h"
#include "net/protocolclient.h"
class QNetworkReply;
#include "core/domain/grabselection.h"

#include <optional>

class SessionData;
class ILoginService;
class IQueryService;
class IPayService;
namespace net { class QueryProtocolState; }

class OrderFlowImpl : public QObject, public IOrderFlowService,
                     public net::ProtocolClient
{
public:
    OrderFlowImpl(HttpTransport &http, NetEvents &events, core::LogBus &log,
                  SessionData &session, net::QueryProtocolState &state,
                  ILoginService &login, IQueryService &query, IPayService &pay);
    ~OrderFlowImpl();
    // 界面直接驱动的入口：选人/选候补车次、一条命令启动购票、候选进队、停止流程。
    // 其余方法（请求、回调、状态迁移）只给状态机动作和 reply 回调用。
    void setSelectedPassengerNames(const QStringList &names) override;
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<QString> &selectedTrains) override;
    void stopTicketFlows() override;
    void submitFromQuery(const SubmitTicketDraft &draft, QChar seatType,
                         const QString &seats, int bedLow, int bedMiddle, int bedHigh) override;
    // 本轮订单的服务端凭据：只有订单流程可写，支付/查票要 token 时由本类显式注入。
    // 返回 const 引用，生命周期跟着 orderContext 走（新一轮 clear() 才失效）。
    const core::orderflow::SubmitRuntime &orderRuntime() const { return orderContext.submitRuntime; }
    // 候选座别：界面拼选择上下文时读这一份，不碰 SessionData。
    const QVector<QChar> &allSeatTypes() const;
    // 分析过程中发现的新座别：由订单流追加到候选信息，界面只发请求。
    void addCandidateSeatType(QChar code) override;
    // 登录失效时由会话域调用：把正在跑的两个流程（订单/候补）都推到 Failed。
    void handleError();
    void candidateEntry(const struct CandidateDateInfo &dInfo) override;

    // 状态机状态对外可查：原先 SessionData 里的 runStatus/candidateRunStatus
    // 是同一份信息的手工副本，现在统一从这里读。
    // 已勾选的乘车人名：乘车人列表回调要靠它把「已选/未选」分组。
    QStringList grabSelectionNames() const { return grabSelection.passengerNames; }

    core::orderflow::OrderFlowState orderState() const override { return orderFlow.state(); }
    core::orderflow::CandidateFlowState candidateState() const override { return candidateFlow.state(); }
    bool isBusy() const override { return orderFlow.isActive() || candidateFlow.isActive(); }

    // 把两个状态机拉回 Idle：上一轮的 Succeeded/Failed 是终态，不会自己离开，
    // 留着会让「已经成功过」的判断一直成立。这里只复位状态，不碰代次——代次由
    // 各流程自己的启动命令推进，「停止全部」走 stopAll()。
    void resetFlows()
    {
        orderFlow.reset();
        candidateFlow.reset();
    }

    // 包裹回包：各自捕获发起时本流程的代次，停止或本流程重开后旧回包直接丢弃。
    // 两条流程的代次独立：候补换代次不会误伤在途订单的轮询回包。
    std::function<void(QNetworkReply *)> orderReply(std::function<void(QNetworkReply *)> handler);
    std::function<void(QNetworkReply *)> candidateReply(std::function<void(QNetworkReply *)> handler);

private:
    // 显式停止全部：两条流程各派发 Cancelled、停各自的计时器、复位状态机并
    // 同时作废两边的在途回包。只有「取消全部」走这里，单条流程的启动不碰对方。
    void stopAll();

    void configureOrderMachines();
    // 状态推进的唯一出口：dispatch 的返回值在这里被消费（见 reportDispatchResult），
    // 调用方不需要（也不应该）再各自判断 DispatchResult。
    core::orderflow::DispatchResult applyOrderEvent(core::orderflow::OrderEvent event);
    core::orderflow::DispatchResult applyCandidateEvent(core::orderflow::CandidateEvent event);
    void reportDispatchResult(const QString &domain, int event, bool isNone,
                              core::orderflow::DispatchResult result);

    // 两条流程共用的失败分流：日志、类别判定、重试预算与排期全在这里，
    // 策略对象与上下文由调用方按流程注入。能否重试由状态机的 Retry 出边决定，
    // 调用点不再传「本步骤处于哪个状态」这种硬编码参数。
    enum class CheckDecision { Proceed, Defer, Fail };
    CheckDecision classifyCheckFailure(core::orderflow::FlowStrategy &strategy,
                                       core::orderflow::FlowContext &context,
                                       const core::ReplyResult &check,
                                       const char *stageKey, bool retryable,
                                       const QString &stageName,
                                       std::function<void()> retryAction);

    // 两个薄适配层：把共用决策映射成各自状态机的事件类型。
    std::optional<core::orderflow::OrderEvent> handleOrderCheck(
        const core::ReplyResult &check, const char *stageKey, const QString &stageName);
    std::optional<core::orderflow::CandidateEvent> handleCandidateCheck(
        const core::ReplyResult &check, const char *stageKey, const QString &stageName);
    void queryDiffDateTicket(const QString &date);
    void queryDiffDateTicketReply(QNetworkReply *reply, const QString &date);
    core::orderflow::CandidateEvent processDiffDateTicketReply(QNetworkReply *reply, const QString &date);
    bool requestCheckUser();
    void checkUserReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processCheckUserReply(QNetworkReply *reply);
    bool initDc();
    void initDcReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processInitDcReply(QNetworkReply *reply);
    // 终态清理钩子：状态机进入 Failed/Cancelled 时统一调用，
    // 各 reply 处理函数不再自己清理。
    void onOrderFlowTerminal(core::orderflow::OrderFlowState state);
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
    void displayWaitTime();
    void queryOderWaitTime();
    void queryOderWaitTimeReply(QNetworkReply *reply);
    void handleWaitTimeout();
    bool requestOrderResult();
    void resultOrderForDcQueueReply(QNetworkReply *reply);
    core::orderflow::OrderEvent processResultOrderForDcQueueReply(QNetworkReply *reply);
    void mayFrozenCurrentTrain(const QString &dispMsg);
    bool completeOrderSuccess();
    void showCandidateWarn(const QString &face_check_code, bool is_show_qrcode);
    void onCandidateFlowTerminal(core::orderflow::CandidateFlowState state);
    bool chechFace();
    void checkFaceReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processCheckFaceReply(QNetworkReply *reply);
    bool submitCandidateOrderRequest();
    void submitCandidateOrderRequestReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processSubmitCandidateOrderRequestReply(QNetworkReply *reply);
    bool passengerInitApi();
    void passengerInitApiReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processPassengerInitApiReply(QNetworkReply *reply);
    bool getCandidateQueueNum();
    void getCandidateQueueNumReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processGetCandidateQueueNumReply(QNetworkReply *reply);
    bool startCandidateDiffDateQueries();
    QString generateCandidateTicketInfo();
    bool confirmHB();
    void confirmHBReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processConfirmHBReply(QNetworkReply *reply);
    bool requestCandidateQueue();
    void candidateQueryQueueReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processCandidateQueryQueueReply(QNetworkReply *reply);
    void sendMail();
    void sendCandidateMail();
    bool completeExistingCandidateSuccess();
    bool completeCandidateSuccess();
    bool prepareCandidateSuccess(const QString &reserve_no);

    // 本轮订单命令的只读快照。所有订单请求都经这两个访问器读草稿/选座，
    // 不再读 SessionData 里那份可被后续查询回包覆盖的共享 SubmitTicketInfo。
    const core::orderflow::SubmitCommand &orderCommand() const;
    const SubmitTicketDraft &orderDraft() const;

    // SessionData 只保留真正跨会话/跨流程的只读数据（车站码表、乘车人名册、
    // apptk/uamtk）。每轮的草稿、token、候补暂存都归两个 FlowContext 所有。
    SessionData &sessionData;
    // 配置只读：网络线程不碰界面线程的活配置对象，每次读取取当前已发布的快照。
    // 返回 shared_ptr 而不是引用：连续两次取快照可能拿到不同对象，引用会悬空。
    AppConfig::ConfigSnapshot config() const;
    // 候补截止时间：服务端只提供有限的档位，流程里会被修正到最接近的一档。
    // 这个是运行期状态，改在流程内保存，不再回写用户配置。
    int candidateEndMinutes() const;
    // 跨域协议状态由组合根持有并把引用注入进来：登录与查票都会改写 leftTicketUrl，
    // 冻结车次在查票与下单两侧共用。
    net::QueryProtocolState &m_state;
    // 兄弟域只经由接口协作：登录态失效要回登录流程、支付要在下单成功后启动、
    // 冻结车次查询问查票域。三者都不认识对方的具体实现。
    ILoginService &m_login;
    IQueryService &m_query;
    IPayService &m_pay;
    // 每条流程一份策略对象：代次、重试预算/计时器、状态校验、回包包装都在里面。
    // 订单与候补不再共用一个代次容器，也不再靠布尔参数在调用点分流。
    core::orderflow::FlowStrategy m_orderStrategy;
    core::orderflow::FlowStrategy m_candidateStrategy;
    // 以下状态由本对象自持。原先它们全是 NetHelper 的成员，构造时按引用借过来，
    // 结果是「谁初始化、谁清理」只能靠约定；现在生命周期跟着流程实现走。
    core::orderflow::OrderFlow orderFlow;
    core::orderflow::CandidateFlow candidateFlow;
    GrabSelection grabSelection;
    QStringList pendingCandidateDates;
    // 轮询与重试计时器都归各自的 FlowStrategy 所有；换代次/进入终态时
    // 由策略对象撤销，这里不再有两条流程成对的计时器成员。
    int orderWaitTime = 0;
    // 服务端候补截止时间档位的就近修正结果；-1 表示沿用用户配置。
    int candidateEndMinutesOverride = -1;
    int nextRequestOrderStatusTime = 0;
    QVariantMap waitOrderInfo;
    QString chooseSeat;
    bool canChooseSeats = false;
    bool canChooseBeds = false;
    bool isCanChooseMid = false;
    // 一次流程的数据都放在上下文里，按 sessionId/token 索引，动作之间不再用成员传值。
    core::orderflow::FlowContext orderContext;
    core::orderflow::FlowContext candidateContext;
};

#endif // NET_ORDERFLOW_ORDERFLOWIMPL_H
