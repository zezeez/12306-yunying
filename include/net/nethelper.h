#ifndef NETHELPER_H
#define NETHELPER_H

#include <QObject>
#include <functional>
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
#include <core/domain/frozentrain.h>
#ifdef HAS_CDN
#include <net/cdn.h>
#endif
#include "net/midstation.h"
#include "core/orderflow/orderflow.h"
#include "core/data/appdata.h"
#include "core/log/log_bus.h"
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
    // 旧式成员函数回调，保留给已有调用点；新代码请直接传 lambda/std::function。
    typedef void (NetHelper::*replyCallBack)(QNetworkReply *);
    // 传输层只认「拿 reply 的普通可调用对象」，不要求回调是 NetHelper 的成员，
    // 这样 net 层的服务（OrderFlowImpl 等）可以自己绑定回调，不必绕道 NetHelper。
    typedef std::function<void(QNetworkReply *)> ReplyHandler;
    inline void netStatInc(enum NETHELPERSTAT stat) {
        Q_ASSERT(stat < ENETHELPERSTATMAX);
        netStatSample[stat]++;
    }
    ReplyHandler bindMember(replyCallBack cb)
    {
        return ReplyHandler([this, cb](QNetworkReply *reply) { (this->*cb)(reply); });
    }
    void setHeader(const QUrl &url, QNetworkRequest &request);
    void setHeader2(const QUrl &url, QNetworkRequest &request);
    void post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb);
    void post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers);
    void anyPost(const QUrl &url, ReqParam &param, const ReplyHandler &rcb);
    void get(const QUrl &url, const ReplyHandler &rcb);
    void get(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType);
    void get(const QUrl &url, const ReplyHandler &rcb, enum QUERYTYPE queryType);
    void get2(const QUrl &url, const ReplyHandler &rcb);
    void get2(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers);
    QNetworkReply *anyGet(const QUrl &url, const ReplyHandler &rcb);
    QNetworkReply *anyGet(const QUrl &url, const ReplyHandler &rcb,
                          QList<std::pair<QString, QString>> &headers);

    // 成员函数回调的兼容重载：绑定 this 后转成 ReplyHandler。
    void post(const QUrl &url, ReqParam &param, replyCallBack rcb) { post(url, param, bindMember(rcb)); }
    void post(const QUrl &url, ReqParam &param, replyCallBack rcb, QList<std::pair<QString, QString>> &headers) { post(url, param, bindMember(rcb), headers); }
    void anyPost(const QUrl &url, ReqParam &param, replyCallBack rcb) { anyPost(url, param, bindMember(rcb)); }
    void get(const QUrl &url, replyCallBack rcb) { get(url, bindMember(rcb)); }
    void get(const QUrl &url, replyCallBack rcb, QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType) { get(url, bindMember(rcb), headers, queryType); }
    void get(const QUrl &url, replyCallBack rcb, enum QUERYTYPE queryType) { get(url, bindMember(rcb), queryType); }
    void get2(const QUrl &url, replyCallBack rcb) { get2(url, bindMember(rcb)); }
    void get2(const QUrl &url, replyCallBack rcb, QList<std::pair<QString, QString>> &headers) { get2(url, bindMember(rcb), headers); }
    QNetworkReply *anyGet(const QUrl &url, replyCallBack rcb) { return anyGet(url, bindMember(rcb)); }
    QNetworkReply *anyGet(const QUrl &url, replyCallBack rcb, QList<std::pair<QString, QString>> &headers) { return anyGet(url, bindMember(rcb), headers); }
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
    void initMy12306Api();
    void initMy12306ApiReply(QNetworkReply *reply);
    // Async
    void getStationNameTxt();
    void getStationNameTxtReply(QNetworkReply *);
    void saveStationNameFile(const QString &fileName, const QByteArray &text);
    bool queryFrozenTrain(const QString &trainDesc);
    void candidateTrain();
    void candidateTrainReply(QNetworkReply *reply);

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

    // 日志统一走 core::LogBus，这里只保留一个同名入口给内部调用点用。
    void logMessage(const QString &message);
    core::LogBus *logBus();

signals:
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

public:
    // 订单/候补服务。NetHelper 只负责传输与协议，具体流程在 OrderFlowImpl 里，
    // 需要直接驱动流程的地方（主窗口、登录流程）从这里取，不再经过一层转发方法。
    OrderFlowImpl *orderFlowService() const { return orderFlowImpl; }

    explicit NetHelper(QObject *parent = nullptr);
    NetHelper(const NetHelper &) Q_DECL_EQ_DELETE;
    NetHelper &operator=(const NetHelper rhs) Q_DECL_EQ_DELETE;
    void getWithHandler(const QUrl &url, const NetworkAdapter::ReplyHandler &handler,
                        QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType,
                        int redirectCount = 0);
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
    core::LogBus m_logBus;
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
