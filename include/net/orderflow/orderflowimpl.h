#ifndef CORE_ORDERFLOW_IMPL_ORDERFLOWIMPL_H
#define CORE_ORDERFLOW_IMPL_ORDERFLOWIMPL_H

#include "net/nethelper.h"

class OrderFlowImpl
{
    friend class NetHelper;

public:
    // 界面直接驱动的入口：选人/选席别、启动购票、候选进队、停止流程。
    // 其余方法（请求、回调、状态迁移）只给状态机动作和 reply 回调用。
    void setSelectedPassengerNames(const QStringList &names);
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<QString> &selectedTrains);
    void setSeatSelectionSnapshot(QChar seatType, const QString &seats,
                                  int bedLow, int bedMiddle, int bedHigh);
    void stopTicketFlows();
    void checkUser();
    void candidateEntry(const struct CandidateDateInfo &dInfo);

    // 状态机状态对外可查：原先 SessionData 里的 runStatus/candidateRunStatus
    // 是同一份信息的手工副本，现在统一从这里读。
    app::OrderFlowState orderState() const { return orderFlow.state(); }
    app::CandidateFlowState candidateState() const { return candidateFlow.state(); }
    bool isBusy() const { return orderFlow.isActive() || candidateFlow.isActive(); }

    // 每次开始新一轮任务前把两个状态机拉回 Idle：上一轮的 Succeeded/Failed
    // 是终态，不会自己离开，留着会让「已经成功过」的判断一直成立。
    void resetFlows()
    {
        orderFlow.reset();
        candidateFlow.reset();
    }

private:
    explicit OrderFlowImpl(NetHelper &owner);

    void configureOrderMachines();
    // 两个轮询计时器没有 QObject 父亲（OrderFlowImpl 不是 QObject），
    // 创建点在请求里、删除点散在停止与两个终态钩子里，统一走这两个方法，
    // 免得再出现「谁负责删」的隐式约定。
    void stopAndDeleteOrderTimer();
    void stopAndDeleteCandidateTimer();
    app::DispatchResult applyOrderEvent(app::OrderEvent event);
    app::DispatchResult applyCandidateEvent(app::CandidateEvent event);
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
    void handleError();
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
    ConfigData &configData;
    app::OrderFlow &orderFlow;
    app::CandidateFlow &candidateFlow;
    GrabSelection &grabSelection;
    QStringList &pendingCandidateDates;
    QTimer *&queryOrderTimer;
    QTimer *&queryCandidateTimer;
    int &orderWaitTime;
    int &nextRequestOrderStatusTime;
    QVariantMap &waitOrderInfo;
    FrozenTrain &frozenTrain;
    QString &queryLeftTicketUrl;
    QString &chooseSeat;
    bool &canChooseSeats;
    bool &canChooseBeds;
    bool &isCanChooseMid;
    // 一次流程的数据都放在上下文里，按 sessionId/token 索引，动作之间不再用成员传值。
    app::FlowContext orderContext;
    app::FlowContext candidateContext;
};

#endif // CORE_ORDERFLOW_IMPL_ORDERFLOWIMPL_H
