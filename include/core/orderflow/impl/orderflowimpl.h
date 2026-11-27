#ifndef CORE_ORDERFLOW_IMPL_ORDERFLOWIMPL_H
#define CORE_ORDERFLOW_IMPL_ORDERFLOWIMPL_H

#include "nethelper.h"

class OrderFlowImpl
{
    friend class NetHelper;

    explicit OrderFlowImpl(NetHelper &owner);

    void configureOrderMachines();
    void setSelectedPassengerNames(const QStringList &names);
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<QString> &selectedTrains);
    void setSeatSelectionSnapshot(QChar seatType, const QString &seats,
                                  int bedLow, int bedMiddle, int bedHigh);
    bool advanceOrderFlow(app::OrderFlowState next);
    bool advanceCandidateFlow(app::CandidateFlowState next);
    void applyOrderFlowResult(app::OrderFlowState next);
    void applyCandidateFlowResult(app::CandidateFlowState next);
    bool isOrderFlow(app::OrderFlowState state) const;
    bool isCandidateFlow(app::CandidateFlowState state) const;
    void stopTicketFlows();
    void queryDiffDateTicket(const QString &date);
    void queryDiffDateTicketReply(QNetworkReply *reply);
    app::CandidateFlowState processDiffDateTicketReply(QNetworkReply *reply);
    void checkUser();
    app::OrderFlowState requestCheckUser();
    void checkUserReply(QNetworkReply *reply);
    app::OrderFlowState processCheckUserReply(QNetworkReply *reply);
    app::OrderFlowState initDc();
    void initDcReply(QNetworkReply *reply);
    app::OrderFlowState processInitDcReply(QNetworkReply *reply);
    void handleError();
    void cleanupOrderFailure();
    app::OrderFlowState submitOrderRequest();
    void submitOrderRequestReply(QNetworkReply *reply);
    app::OrderFlowState processSubmitOrderRequestReply(QNetworkReply *reply);
    app::OrderFlowState checkOrderInfo();
    void checkOrderInfoReply(QNetworkReply *reply);
    app::OrderFlowState processCheckOrderInfoReply(QNetworkReply *reply);
    app::OrderFlowState getQueueCount();
    void getQueueCountReply(QNetworkReply *reply);
    app::OrderFlowState processGetQueueCountReply(QNetworkReply *reply);
    QString getCommitSeatStr();
    QString getCommitBedStr();
    app::OrderFlowState confirmSingle();
    void confirmSingleReply(QNetworkReply *reply);
    app::OrderFlowState processConfirmSingleReply(QNetworkReply *reply);
    app::OrderFlowState confirmSingleForQueue();
    void confirmSingleForQueueReply(QNetworkReply *reply);
    app::OrderFlowState processConfirmSingleForQueueReply(QNetworkReply *reply);
    app::OrderFlowState startOrderWaitingQueue();
    void displayWaitTime();
    void queryOderWaitTime();
    void queryOderWaitTimeReply(QNetworkReply *reply);
    app::OrderFlowState resultOrderForDcQueue();
    app::OrderFlowState requestOrderResult();
    void resultOrderForDcQueueReply(QNetworkReply *reply);
    app::OrderFlowState processResultOrderForDcQueueReply(QNetworkReply *reply);
    void mayFrozenCurrentTrain(const QString &dispMsg);
    app::OrderFlowState completeOrderSuccess();
    void showCandidateWarn(const QString &face_check_code, bool is_show_qrcode);
    void cleanupCandidateFailure();
    void candidateEntry(const struct CandidateDateInfo &dInfo);
    app::CandidateFlowState chechFace(const struct CandidateDateInfo &dInfo);
    void checkFaceReply(QNetworkReply *reply);
    app::CandidateFlowState processCheckFaceReply(QNetworkReply *reply);
    app::CandidateFlowState submitCandidateOrderRequest();
    void submitCandidateOrderRequestReply(QNetworkReply *reply);
    app::CandidateFlowState processSubmitCandidateOrderRequestReply(QNetworkReply *reply);
    app::CandidateFlowState passengerInitApi();
    void passengerInitApiReply(QNetworkReply *reply);
    app::CandidateFlowState processPassengerInitApiReply(QNetworkReply *reply);
    app::CandidateFlowState getCandidateQueueNum();
    void getCandidateQueueNumReply(QNetworkReply *reply);
    app::CandidateFlowState processGetCandidateQueueNumReply(QNetworkReply *reply);
    app::CandidateFlowState startCandidateDiffDateQueries();
    QString generateCandidateTicketInfo();
    app::CandidateFlowState confirmHB();
    void confirmHBReply(QNetworkReply *reply);
    app::CandidateFlowState processConfirmHBReply(QNetworkReply *reply);
    app::CandidateFlowState requestCandidateQueue();
    void candidateQueryQueueReply(QNetworkReply *reply);
    app::CandidateFlowState processCandidateQueryQueueReply(QNetworkReply *reply);
    void sendMail();
    void sendCandidateMail();
    app::CandidateFlowState prepareCandidateSuccess(const QString &reserve_no);
    app::CandidateFlowState completeExistingCandidateSuccess();
    app::CandidateFlowState completeCandidateSuccess(const QString &reserve_no);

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
};

#endif // CORE_ORDERFLOW_IMPL_ORDERFLOWIMPL_H
