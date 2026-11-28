#ifndef NETHELPER_H
#define NETHELPER_H

#include <QObject>
#include <QMap>
#include <QHash>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkReply>
#include <QTimer>
#include <QPointer>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QTemporaryFile>
#include <frozentrain.h>
#ifdef HAS_CDN
#include <cdn.h>
#endif
#include "serverip.h"
#include "midstation.h"
#include "core/orderflow/orderflow.h"
#include "app/data/appdata.h"
#include "core/domain/grabselection.h"
#include "core/net/request_params.h"
#include "net/networkadapter.h"

enum QUERYTYPE {
    EQUERYDEFAULT,
    EQUERYSTOPSTATIONSHOW,
    EQUERYSTOPSTATIONANALYSIS,
};

class QNetworkReply;

using ReqParam = core::RequestParams;

class OrderFlowImpl;
class QueryTicket;

class NetHelper : public QObject
{
    Q_OBJECT
public:
    enum NETHELPERSTAT {
        ESUBMIT = 0,
        ESUBMITFAILED,
        ECANDIDATE,
        ECANDIDATEFAILED,
        ENETERR,
        EBADREPLY,
        ENETHELPERSTATMAX,
    };
    enum UiMessageType {
        WarningMessage,
        InformationMessage
    };
    ~NetHelper();
    static NetHelper *instance();
    typedef void (NetHelper::*replyCallBack)(QNetworkReply *);
    inline void netStatInc(enum NETHELPERSTAT stat) {
        Q_ASSERT(stat < ENETHELPERSTATMAX);
        netStatSample[stat]++;
    }
    void setHeader(const QUrl &url, QNetworkRequest &request);
    void setHeader2(const QUrl &url, QNetworkRequest &request);
    void post(const QUrl &url, ReqParam &param, replyCallBack rcb);
    void post(const QUrl &url, ReqParam &param, replyCallBack rcb, QList<std::pair<QString, QString>> &headers);
    void anyPost(const QUrl &url, ReqParam &param, replyCallBack rcb);
    void get(const QUrl &url, replyCallBack rcb);
    void get(const QUrl &url, replyCallBack rcb, QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType);
    void get(const QUrl &url, replyCallBack rcb, enum QUERYTYPE queryType);
    void get2(const QUrl &url, replyCallBack rcb);
    void get2(const QUrl &url, replyCallBack rcb, QList<std::pair<QString, QString>> &headers);
    QNetworkReply *anyGet(const QUrl &url, replyCallBack rcb);
    QNetworkReply *anyGet(const QUrl &url, replyCallBack rcb,
                          QList<std::pair<QString, QString>> &headers);
    void resetRefererUrl();
    void ignoreReply(QNetworkReply *reply);
    void leftTicketInit();
    void leftTicketInitReply(QNetworkReply *reply);
    void initLoginCookie();
    void initLoginCookieReply(QNetworkReply *reply);
    void getLoginConf();
    void getLoginConfReply(QNetworkReply *reply);
    void onLogin();
    void onSmsVerificationLogin(const QString &verification_code);
    void onLoginUamReply(QNetworkReply *reply);
    void isUamLogin();
    int caculateRTTDelay(QNetworkReply *reply, enum QNetworkReply::NetworkError errorNo);
    void isUamLoginReply(QNetworkReply *reply);
    int checkReplyOk(QNetworkReply *reply);
    int replyIsOk(QNetworkReply *reply, QVariantMap &varMap);
    void loginForUam(ReqParam &param);
    void loginForUamReply(QNetworkReply *reply);
    void loginForLocationPasscode(ReqParam &param);
    void loginForLocation();
    void loginForLocationPasscodeReply(QNetworkReply *reply);
    void loginIndex();
    void keepLogin();
    void loginSuccess();
    void logout();
    void logoutReply(QNetworkReply *reply);
    void createQrCode();
    void createQrCodeReply(QNetworkReply *reply);
    void checkQrCode(const QString &uuid);
    void checkQrCodeReply(QNetworkReply *reply);
    void sendSmsRequest(const QString &idCardNumTail);
    void sendSmsRequestReply(QNetworkReply *reply);
    void queryTicket();
    void queryTicketReply(QNetworkReply *reply);
    void queryDiffDateTicket(const QString &date);
    void queryDiffDateTicketReply(QNetworkReply *reply);
    void queryStationTicket(const QString &staFromCode, const QString &staToCode);
    void queryStationTicketReply(QNetworkReply *reply);
    void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType);
    void queryTrainStopStationReply(QNetworkReply *reply);
    void passportUamtk();
    void passportUamtkReply(QNetworkReply *reply);
    void passportUamtkClient(const QString &apptk);
    void passportUamtkClientReply(QNetworkReply *reply);
    void userIsLogin();
    void getPassengerInfo();
    void getPassengerInfoReply(QNetworkReply *reply);
    void passengerInitDc();
    void checkUser();
    void stopTicketFlows();
    void setSelectedPassengerNames(const QStringList &names);
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<QString> &selectedTrains);
    void setSeatSelectionSnapshot(QChar seatType, const QString &seats,
                                  int bedLow, int bedMiddle, int bedHigh);
    void checkUserReply(QNetworkReply *reply);
    app::OrderFlowState initDc();
    void initDcReply(QNetworkReply *reply);
    void initMy12306Api();
    void initMy12306ApiReply(QNetworkReply *reply);
    void handleError();
    app::OrderFlowState submitOrderRequest();
    void submitOrderRequestReply(QNetworkReply *reply);
    app::OrderFlowState checkOrderInfo();
    void checkOrderInfoReply(QNetworkReply *reply);
    app::OrderFlowState getQueueCount();
    void getQueueCountReply(QNetworkReply *reply);
    app::OrderFlowState confirmSingle();
    void confirmSingleReply(QNetworkReply *reply);
    // Async
    app::OrderFlowState confirmSingleForQueue();
    void confirmSingleForQueueReply(QNetworkReply *reply);
    void displayWaitTime();
    void queryOderWaitTime();
    void queryOderWaitTimeReply(QNetworkReply *reply);
    app::OrderFlowState resultOrderForDcQueue();
    void resultOrderForDcQueueReply(QNetworkReply *reply);
    void getStationNameTxt();
    void getStationNameTxtReply(QNetworkReply *);
    void saveStationNameFile(const QString &fileName, const QByteArray &text);
    void mayFrozenCurrentTrain(const QString &dispMsg);
    bool queryFrozenTrain(const QString &trainDesc);
    void candidateTrain();
    void candidateTrainReply(QNetworkReply *reply);
    void showCandidateWarn(const QString &face_check_code, bool is_show_qrcode);
    void candidateEntry(const struct CandidateDateInfo &dInfo);
    app::CandidateFlowState chechFace(const struct CandidateDateInfo &dInfo);
    void checkFaceReply(QNetworkReply *reply);
    app::CandidateFlowState submitCandidateOrderRequest();
    void submitCandidateOrderRequestReply(QNetworkReply *reply);
    app::CandidateFlowState passengerInitApi();
    void passengerInitApiReply(QNetworkReply *reply);
    app::CandidateFlowState getCandidateQueueNum();
    void getCandidateQueueNumReply(QNetworkReply *reply);
    QString generateCandidateTicketInfo();
    app::CandidateFlowState confirmHB();
    void confirmHBReply(QNetworkReply *reply);
    void candidateQueryQueueReply(QNetworkReply *reply);
    void sendMail();
    void sendCandidateMail();
    app::CandidateFlowState prepareCandidateSuccess(const QString &reserve_no);

    // 起售查询
    void queryScName(const QString &staCode);
    void queryScNameReply(QNetworkReply *reply);
    void queryAllCacheSaleTime();
    void queryAllCacheSaleTimeReply(QNetworkReply *reply);
    void queryLcTime(const QString &staCode, const QString &date);
    void queryLcTimeReply(QNetworkReply *reply);

    // 微信通知
    void sendWxNotify(const QString &sendKey, const QString &msg);
    void sendWxNotifyReply(QNetworkReply *reply);
    void queryWxNotifyStatus(const QString &pushId, const QString &readKey);
    void queryWxNotifyStatusReply(QNetworkReply *reply);

    void getMyPublicIp();
    void getMyPublicIpReply(QNetworkReply *reply);

    // 支付
    void queryNoCompleteOrder();
    void queryNoCompleteOrderReply(QNetworkReply *reply);
    void payNoCompleteOrder(const QString &sequenceNo, const QString &arriveTime);
    void payNoCompleteOrderReply(QNetworkReply *reply);
    void payOrderInit();
    void payOrderInitReply(QNetworkReply *reply);
    void payCheckNew();
    void payCheckNewReply(QNetworkReply *reply);
    void payGateway();
    void payGatewayReply(QNetworkReply *reply);
    void payWebBusiness();
    void payWebBusinessReply(QNetworkReply *reply);
    void handlePayError();

    // 候补支付
    void cqueryQueue();
    void cqueryQueueReply(QNetworkReply *reply);
    void cpayNoCompleteOrder(const QString &reserveNo);
    void cpayNoCompleteOrderReply(QNetworkReply *reply);
    void cpayOrderInit();
    void cpayOrderInitReply(QNetworkReply *reply);
    void cpayCheck();
    void cpayCheckReply(QNetworkReply *reply);

    // 检查更新
    void checkUpdate();
    void checkUpdateReply(QNetworkReply *reply);
    void downloadFile(const QString &fileUrl);
    void downloadFileReply(QNetworkReply *reply);
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void cancelDownload();

    // 获取CDN
#ifdef HAS_CDN
    void getCdn();
    void getCdnReply(QNetworkReply *reply);

    void getIpLocation(const QString &ip);
    void getIpLocationReply(QNetworkReply *reply);
#endif

signals:
    void logMessage(const QString &message);
    void messageBoxRequested(int type, const QString &title, const QString &message);
    void statisticsUpdated(const QVector<int> &values);
    void delayUpdated(int milliseconds);
    void networkQualityUpdated(int milliseconds);
    void loginSucceeded();
    void loginExpired();
    void logoutSucceeded();
    void hideQrCodeTabRequested();
    void showQrCodeTabRequested();
    void showSmsVerificationRequested();
    void hideSmsVerificationRequested();
    void hideUserNamePasswordRequested();
    void showUserNamePasswordRequested();
    void showLoadingQrCodeRequested();
    void loadedQrCodeReceived(const QVariantMap &data);
    void qrCodeStatusChanged(int status);
    void loginReminderChanged(const QString &message);
    void loginServerLocationChanged(const QString &ip, const QString &location);
    void mainWindowShowRequested();
    void statusMessageRequested(const QString &message);
    void stationNamesReceived(const QByteArray &data);
    void ticketDataReceived(const QVariantMap &data);
    void stopStationDataReceived(const QVariantMap &data);
    void passengerDialogHideRequested();
    void passengerListsUpdated(const QStringList &selected,
                               const QStringList &unselected);
    void grabToggleRequested();
    void musicToggleRequested();
    void mailRequested(const QString &content);
    void wxNotifyRequested(const QString &message);
    void paymentPageOpenRequested(const QUrl &url);
    void midStationNotificationRequested(const QString &title, const QString &message,
                                         const QString &icon, const QString &url);
    void wxNotifyReplyReceived(const QVariantMap &data);
    void wxNotifyStatusReceived(const QVariantMap &data);
    void candidateDialogCloseRequested();
    void saleTimeDataReceived(const QVariantMap &data);
    void allSaleTimeDataReceived(const QVariantMap &data);
    void lcTimeDataReceived(const QVariantMap &data);
    void updateInfoReceived(const QVariantMap &data);
    void downloadProgressInitialized(qint64 receivedBytes, qint64 lastTime);
    void downloadFailed(const QUrl &url);
    void downloadFinished(const QUrl &url, const QByteArray &contents);
    void downloadProgressUpdated(qint64 bytesReceived, qint64 bytesTotal);
#ifdef HAS_CDN
    void cdnAvailabilityUpdated(int count);
#endif
public slots:

private:
    friend class OrderFlowImpl;

    explicit NetHelper(QObject *parent = nullptr);
    NetHelper(const NetHelper &) Q_DECL_EQ_DELETE;
    NetHelper &operator=(const NetHelper rhs) Q_DECL_EQ_DELETE;
    void configureOrderMachines();
    app::OrderFlowState requestCheckUser();
    app::OrderFlowState startOrderWaitingQueue();
    app::OrderFlowState requestOrderResult();
    app::CandidateFlowState requestCandidateQueue();
    app::CandidateFlowState startCandidateDiffDateQueries();
    app::OrderFlowState completeOrderSuccess();
    app::CandidateFlowState completeExistingCandidateSuccess();
    app::CandidateFlowState completeCandidateSuccess(const QString &reserveNo);
    void cleanupOrderFailure();
    void cleanupCandidateFailure();
    void applyOrderFlowResult(app::OrderFlowState next);
    void applyCandidateFlowResult(app::CandidateFlowState next);
    app::OrderFlowState processCheckUserReply(QNetworkReply *reply);
    app::OrderFlowState processInitDcReply(QNetworkReply *reply);
    app::OrderFlowState processSubmitOrderRequestReply(QNetworkReply *reply);
    app::OrderFlowState processCheckOrderInfoReply(QNetworkReply *reply);
    app::OrderFlowState processGetQueueCountReply(QNetworkReply *reply);
    app::OrderFlowState processConfirmSingleReply(QNetworkReply *reply);
    app::OrderFlowState processConfirmSingleForQueueReply(QNetworkReply *reply);
    app::OrderFlowState processResultOrderForDcQueueReply(QNetworkReply *reply);
    app::CandidateFlowState processDiffDateTicketReply(QNetworkReply *reply);
    app::CandidateFlowState processCheckFaceReply(QNetworkReply *reply);
    app::CandidateFlowState processSubmitCandidateOrderRequestReply(QNetworkReply *reply);
    app::CandidateFlowState processPassengerInitApiReply(QNetworkReply *reply);
    app::CandidateFlowState processGetCandidateQueueNumReply(QNetworkReply *reply);
    app::CandidateFlowState processConfirmHBReply(QNetworkReply *reply);
    app::CandidateFlowState processCandidateQueryQueueReply(QNetworkReply *reply);
    QString getCommitSeatStr();
    QString getCommitBedStr();
    void getWithHandler(const QUrl &url, const NetworkAdapter::ReplyHandler &handler,
                        QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType);
    bool advanceOrderFlow(app::OrderFlowState next);
    bool advanceCandidateFlow(app::CandidateFlowState next);
    bool isOrderFlow(app::OrderFlowState state) const;
    bool isCandidateFlow(app::CandidateFlowState state) const;
    app::OrderFlow orderFlow;
    app::CandidateFlow candidateFlow;
    SessionData sessionData_;
    GrabSelection grabSelection;
    QStringList pendingCandidateDates;
    NetworkAdapter networkAdapter;
    QPointer<QNetworkReply> downloadReply;
    OrderFlowImpl *orderFlowImpl = nullptr;
    QueryTicket *queryTicketImpl = nullptr;

public:
    SessionData &sessionData()
    {
        return sessionData_;
    }

    QTimer *queryOrderTimer;
    QTimer *queryCandidateTimer;
    int orderWaitTime;
    int nextRequestOrderStatusTime;
    QVariantMap waitOrderInfo;
    QMap<QNetworkReply *, qint64> rttMap;
    QVector<int> rttSamples;
    FrozenTrain frozenTrain;
    QString queryLeftTicketUrl;
    QString chooseSeat;
    bool canChooseSeats;
    bool canChooseBeds;
    bool isCanChooseMid;
    QVector<int> netStatSample;
    QVector<QString> cdnList;
    QVector<QVector<int>> statSnapshot;
    QTimer *capSnapTimer;
    QTimer *rttDelayTimer;
    QTimer *keepLoginTimer;
#ifdef HAS_CDN
    Cdn cdn;
#endif
    QUrl refererUrl;

    QString publicIp;
    QVariantMap payForm;

    QList<std::pair<QTemporaryFile *, int>> tempFilesList;
    MidTrainQuery midTrain;
};


#endif // NETHELPER_H
