#ifndef NET_ORDERFLOW_ORDERFLOWIMPL_H
#define NET_ORDERFLOW_ORDERFLOWIMPL_H

#include "core/data/appconfig.h"
#include "net/nethelper.h"
#include "net/orderflow/iorderflowservice.h"
#include "core/domain/grabselection.h"

class OrderFlowImpl : public IOrderFlowService
{
    friend class NetHelper;

public:
    explicit OrderFlowImpl(NetHelper &owner);
    ~OrderFlowImpl();
    // 界面直接驱动的入口：选人/选席别、启动购票、候选进队、停止流程。
    // 其余方法（请求、回调、状态迁移）只给状态机动作和 reply 回调用。
    void setSelectedPassengerNames(const QStringList &names) override;
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<QString> &selectedTrains) override;
    void setSeatSelectionSnapshot(QChar seatType, const QString &seats,
                                  int bedLow, int bedMiddle, int bedHigh) override;
    void stopTicketFlows() override;
    void checkUser() override;
    // 界面选好车次后的交接点：把一份纯数据交给订单流，界面不再碰 SessionData。
    void prepareSubmit(const struct SubmitTicketDraft &draft) override;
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

    app::OrderFlowState orderState() const override { return orderFlow.state(); }
    app::CandidateFlowState candidateState() const override { return candidateFlow.state(); }
    bool isBusy() const override { return orderFlow.isActive() || candidateFlow.isActive(); }

    // 每次开始新一轮任务前把两个状态机拉回 Idle：上一轮的 Succeeded/Failed
    // 是终态，不会自己离开，留着会让「已经成功过」的判断一直成立。
    void resetFlows()
    {
        orderFlow.reset();
        candidateFlow.reset();
    }

private:

    void configureOrderMachines();
    // 两个轮询计时器没有 QObject 父亲（OrderFlowImpl 不是 QObject），
    // 创建点在请求里、删除点散在停止与两个终态钩子里，统一走这两个方法，
    // 免得再出现「谁负责删」的隐式约定。
    void stopAndDeleteOrderTimer();
    void stopAndDeleteCandidateTimer();
    // 状态推进的唯一出口：dispatch 的返回值在这里被消费（见 reportDispatchResult），
    // 调用方不需要（也不应该）再各自判断 DispatchResult。
    app::DispatchResult applyOrderEvent(app::OrderEvent event);
    app::DispatchResult applyCandidateEvent(app::CandidateEvent event);
    void reportDispatchResult(const QString &domain, int event, bool isNone,
                              app::DispatchResult result);
    bool isOrderFlow(app::OrderFlowState state) const;
    bool isCandidateFlow(app::CandidateFlowState state) const;
    void queryDiffDateTicket(const QString &date);
    void queryDiffDateTicketReply(QNetworkReply *reply, const QString &date);
    app::CandidateEvent processDiffDateTicketReply(QNetworkReply *reply, const QString &date);
    bool requestCheckUser();
    void checkUserReply(QNetworkReply *reply);
    app::OrderEvent processCheckUserReply(QNetworkReply *reply);
    bool initDc();
    void initDcReply(QNetworkReply *reply);
    app::OrderEvent processInitDcReply(QNetworkReply *reply);
    // 终态清理钩子：状态机进入 Failed/Cancelled 时统一调用，
    // 各 reply 处理函数不再自己清理。
    void onOrderFlowTerminal(app::OrderFlowState state);
    bool submitOrderRequest();
    void submitOrderRequestReply(QNetworkReply *reply);
    app::OrderEvent processSubmitOrderRequestReply(QNetworkReply *reply);
    bool checkOrderInfo();
    void checkOrderInfoReply(QNetworkReply *reply);
    app::OrderEvent processCheckOrderInfoReply(QNetworkReply *reply);
    bool getQueueCount();
    void getQueueCountReply(QNetworkReply *reply);
    app::OrderEvent processGetQueueCountReply(QNetworkReply *reply);
    QString getCommitSeatStr();
    QString getCommitBedStr();
    bool confirmSingle();
    void confirmSingleReply(QNetworkReply *reply);
    app::OrderEvent processConfirmSingleReply(QNetworkReply *reply);
    bool confirmSingleForQueue();
    void confirmSingleForQueueReply(QNetworkReply *reply);
    app::OrderEvent processConfirmSingleForQueueReply(QNetworkReply *reply);
    bool startOrderWaitingQueue();
    void displayWaitTime();
    void queryOderWaitTime();
    void queryOderWaitTimeReply(QNetworkReply *reply);
    void handleWaitTimeout();
    bool requestOrderResult();
    void resultOrderForDcQueueReply(QNetworkReply *reply);
    app::OrderEvent processResultOrderForDcQueueReply(QNetworkReply *reply);
    void mayFrozenCurrentTrain(const QString &dispMsg);
    bool completeOrderSuccess();
    void showCandidateWarn(const QString &face_check_code, bool is_show_qrcode);
    void onCandidateFlowTerminal(app::CandidateFlowState state);
    bool chechFace();
    void checkFaceReply(QNetworkReply *reply);
    app::CandidateEvent processCheckFaceReply(QNetworkReply *reply);
    bool submitCandidateOrderRequest();
    void submitCandidateOrderRequestReply(QNetworkReply *reply);
    app::CandidateEvent processSubmitCandidateOrderRequestReply(QNetworkReply *reply);
    bool passengerInitApi();
    void passengerInitApiReply(QNetworkReply *reply);
    app::CandidateEvent processPassengerInitApiReply(QNetworkReply *reply);
    bool getCandidateQueueNum();
    void getCandidateQueueNumReply(QNetworkReply *reply);
    app::CandidateEvent processGetCandidateQueueNumReply(QNetworkReply *reply);
    bool startCandidateDiffDateQueries();
    QString generateCandidateTicketInfo();
    bool confirmHB();
    void confirmHBReply(QNetworkReply *reply);
    app::CandidateEvent processConfirmHBReply(QNetworkReply *reply);
    bool requestCandidateQueue();
    void candidateQueryQueueReply(QNetworkReply *reply);
    app::CandidateEvent processCandidateQueryQueueReply(QNetworkReply *reply);
    void sendMail();
    void sendCandidateMail();
    bool completeExistingCandidateSuccess();
    bool completeCandidateSuccess();
    bool prepareCandidateSuccess(const QString &reserve_no);

    NetHelper &owner;
    SessionData &sessionData;
    // 配置只读：网络线程不碰界面线程的活配置对象，每次读取取当前已发布的快照。
    // 返回 shared_ptr 而不是引用：连续两次取快照可能拿到不同对象，引用会悬空。
    AppConfig::ConfigSnapshot config() const;
    // 候补截止时间：服务端只提供有限的档位，流程里会被修正到最接近的一档。
    // 这个是运行期状态，改在流程内保存，不再回写用户配置。
    int candidateEndMinutes() const;
    // 跨域协议状态仍由 NetHelper 拥有：登录与查票都会改写 queryLeftTicketUrl，
    // 冻结车次在查票与下单两侧共用。
    FrozenTrain &frozenTrain;
    QString &queryLeftTicketUrl;
    // 以下状态由本对象自持。原先它们全是 NetHelper 的成员，构造时按引用借过来，
    // 结果是「谁初始化、谁清理」只能靠约定；现在生命周期跟着流程实现走。
    app::OrderFlow orderFlow;
    app::CandidateFlow candidateFlow;
    GrabSelection grabSelection;
    QStringList pendingCandidateDates;
    QTimer *queryOrderTimer = nullptr;
    QTimer *queryCandidateTimer = nullptr;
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
    app::FlowContext orderContext;
    app::FlowContext candidateContext;
};

#endif // NET_ORDERFLOW_ORDERFLOWIMPL_H
