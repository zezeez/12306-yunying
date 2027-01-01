#include "app/shell/networkfacade.h"

#include "core/domain/station_directory.h"

#include <utility>

namespace app {

SupportProxy::SupportProxy(net::NetworkExecutor *executor, ISupportService *impl,
                           net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void SupportProxy::checkUpdate()
{
    postToNet([](ISupportService &s) { s.checkUpdate(); });
}

void SupportProxy::downloadFile(const QString &fileUrl, quint64 roundId)
{
    postToNet([fileUrl, roundId](ISupportService &s) { s.downloadFile(fileUrl, roundId); });
}

void SupportProxy::cancelDownload()
{
    postToNet([](ISupportService &s) { s.cancelDownload(); });
}

void SupportProxy::sendWxNotify(const QString &sendKey, const QString &msg, quint64 requestId)
{
    postToNet([sendKey, msg, requestId](ISupportService &s) {
        s.sendWxNotify(sendKey, msg, requestId);
    });
}

void SupportProxy::queryWxNotifyStatus(const QString &pushId, const QString &readKey,
                                       quint64 requestId)
{
    postToNet([pushId, readKey, requestId](ISupportService &s) {
        s.queryWxNotifyStatus(pushId, readKey, requestId);
    });
}

void SupportProxy::sendWebhook(const QString &url, const QByteArray &payload,
                               quint64 requestId)
{
    postToNet([url, payload, requestId](ISupportService &s) {
        s.sendWebhook(url, payload, requestId);
    });
}

LoginProxy::LoginProxy(net::NetworkExecutor *executor, ILoginService *impl,
                       net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void LoginProxy::initLoginCookie()
{
    postToNet([](ILoginService &s) { s.initLoginCookie(); });
}

void LoginProxy::getLoginConf()
{
    postToNet([](ILoginService &s) { s.getLoginConf(); });
}

void LoginProxy::onLogin()
{
    postToNet([](ILoginService &s) { s.onLogin(); });
}

void LoginProxy::onSmsVerificationLogin(const QString &verification_code)
{
    postToNet([verification_code](ILoginService &s) { s.onSmsVerificationLogin(verification_code); });
}

void LoginProxy::createQrCode()
{
    postToNet([](ILoginService &s) { s.createQrCode(); });
}

void LoginProxy::pauseQrPolling()
{
    postToNet([](ILoginService &s) { s.pauseQrPolling(); });
}

void LoginProxy::resumeQrPolling()
{
    postToNet([](ILoginService &s) { s.resumeQrPolling(); });
}

void LoginProxy::exitQrPolling()
{
    postToNet([](ILoginService &s) { s.exitQrPolling(); });
}

void LoginProxy::sendSmsRequest(const QString &idCardNumTail)
{
    postToNet([idCardNumTail](ILoginService &s) { s.sendSmsRequest(idCardNumTail); });
}

void LoginProxy::exitSmsWaiting()
{
    postToNet([](ILoginService &s) { s.exitSmsWaiting(); });
}

void LoginProxy::logout()
{
    postToNet([](ILoginService &s) { s.logout(); });
}

void LoginProxy::reportSessionLost()
{
    postToNet([](ILoginService &s) { s.reportSessionLost(); });
}

core::loginflow::LoginFlowState LoginProxy::loginFlowState() const
{
    return isAlive() ? m_impl->loginFlowState() : core::loginflow::LoginFlowState();
}

PayProxy::PayProxy(net::NetworkExecutor *executor, IPayService *impl,
                   net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void PayProxy::queryNoCompleteOrder()
{
    postToNet([](IPayService &s) { s.queryNoCompleteOrder(); });
}

void PayProxy::cqueryQueue()
{
    postToNet([](IPayService &s) { s.cqueryQueue(); });
}

void PayProxy::cancelManualPayQuery()
{
    postToNet([](IPayService &s) { s.cancelManualPayQuery(); });
}

void PayProxy::warmPublicIp()
{
    postToNet([](IPayService &s) { s.warmPublicIp(); });
}

void PayProxy::payAfterOrderSucceeded()
{
    postToNet([](IPayService &s) { s.payAfterOrderSucceeded(); });
}

void PayProxy::payAfterCandidateSucceeded()
{
    postToNet([](IPayService &s) { s.payAfterCandidateSucceeded(); });
}

void PayProxy::setSubmitToken(const QString &token)
{
    postToNet([token](IPayService &s) { s.setSubmitToken(token); });
}

core::payflow::PayFlowState PayProxy::payState() const
{
    return isAlive() ? m_impl->payState() : core::payflow::PayFlowState();
}

QueryProxy::QueryProxy(net::NetworkExecutor *executor, IQueryService *impl,
                       net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void QueryProxy::leftTicketInit()
{
    postToNet([](IQueryService &s) { s.leftTicketInit(); });
}

void QueryProxy::preconnectTicketHost()
{
    postToNet([](IQueryService &s) { s.preconnectTicketHost(); });
}

void QueryProxy::queryTicket(const core::analysis::AnalysisRequest &input)
{
    postToNet([input](IQueryService &s) { s.queryTicket(input); });
}

bool QueryProxy::tryBeginTicketQuery()
{
    // 原子单飞名额（NET_THREAD_EXEMPT）：存活时可直接占用，关停后拒绝。
    return isAlive() && m_impl->tryBeginTicketQuery();
}

void QueryProxy::cancelTicketQuery()
{
    postToNet([](IQueryService &s) { s.cancelTicketQuery(); });
}

bool QueryProxy::isTicketQueryInFlight() const
{
    return isAlive() && m_impl->isTicketQueryInFlight();
}

void QueryProxy::queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType)
{
    postToNet([args, queryType](IQueryService &s) { s.queryTrainStopStation(args, queryType); });
}

void QueryProxy::restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                        const QMap<QString, QString> &trainNoMap,
                                        const QList<QString> &selectedSeatType,
                                        int passengerCount)
{
    postToNet([selectedTrains, trainNoMap, selectedSeatType, passengerCount](IQueryService &s) {
        s.restartMidStationQuery(selectedTrains, trainNoMap, selectedSeatType, passengerCount);
    });
}

OrderFlowProxy::OrderFlowProxy(net::NetworkExecutor *executor, IOrderFlowService *impl,
                               net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void OrderFlowProxy::setSelectedPassengerNames(const QStringList &names)
{
    postToNet([names](IOrderFlowService &s) { s.setSelectedPassengerNames(names); });
}

void OrderFlowProxy::setSelectedPassengerItems(const QList<core::Passenger> &items)
{
    postToNet([items](IOrderFlowService &s) { s.setSelectedPassengerItems(items); });
}

void OrderFlowProxy::setCandidateSelectionSnapshot(
    const QList<QString> &seatTypes, const QSet<core::TrainIdentifyKey> &selectedTrains)
{
    postToNet([seatTypes, selectedTrains](IOrderFlowService &s) {
        s.setCandidateSelectionSnapshot(seatTypes, selectedTrains);
    });
}

void OrderFlowProxy::stopTicketFlows()
{
    postToNet([](IOrderFlowService &s) { s.stopTicketFlows(); });
}

void OrderFlowProxy::submitFromQuery(const SubmitTicketDraft &draft, QChar seatType,
                                     const QString &seats, int bedLow, int bedMiddle, int bedHigh)
{
    postToNet([draft, seatType, seats, bedLow, bedMiddle, bedHigh](IOrderFlowService &s) {
        s.submitFromQuery(draft, seatType, seats, bedLow, bedMiddle, bedHigh);
    });
}

void OrderFlowProxy::addCandidateSeatType(QChar code)
{
    postToNet([code](IOrderFlowService &s) { s.addCandidateSeatType(code); });
}

void OrderFlowProxy::candidateEntry(const CandidateDateInfo &dInfo)
{
    postToNet([dInfo](IOrderFlowService &s) { s.candidateEntry(dInfo); });
}

core::orderflow::OrderFlowState OrderFlowProxy::orderState() const
{
    return isAlive() ? m_impl->orderState() : core::orderflow::OrderFlowState();
}

core::orderflow::CandidateFlowState OrderFlowProxy::candidateState() const
{
    return isAlive() ? m_impl->candidateState() : core::orderflow::CandidateFlowState();
}

bool OrderFlowProxy::isBusy() const
{
    return isAlive() && m_impl->isBusy();
}

NetworkFacade::NetworkFacade(net::NetworkExecutor *executor, ISupportService *support,
                             ILoginService *login, IPayService *pay, IQueryService *query,
                             IFrozenTrainService *frozenTrains, ISaleTimeService *saleTime,
                             IPassengerService *passenger, IOrderFlowService *orderFlow,
                             net::AliveToken alive, QObject *parent)
    : QObject(parent)
    , m_alive(std::move(alive))
    , m_support(std::make_unique<SupportProxy>(executor, support, m_alive, this))
    , m_login(std::make_unique<LoginProxy>(executor, login, m_alive, this))
    , m_pay(std::make_unique<PayProxy>(executor, pay, m_alive, this))
    , m_query(std::make_unique<QueryProxy>(executor, query, m_alive, this))
    , m_frozenTrains(std::make_unique<FrozenTrainProxy>(executor, frozenTrains, m_alive, this))
    , m_saleTime(std::make_unique<SaleTimeProxy>(executor, saleTime, m_alive, this))
    , m_passenger(std::make_unique<PassengerProxy>(executor, passenger, m_alive, this))
    , m_orderFlow(std::make_unique<OrderFlowProxy>(executor, orderFlow, m_alive, this))
{
}

void NetworkFacade::shutdown()
{
    m_alive->store(false, std::memory_order_release);
    // 代理析构会自动断开与网络实现的全部连接；此后界面已无网络域指针。
    m_support.reset();
    m_login.reset();
    m_pay.reset();
    m_query.reset();
    m_frozenTrains.reset();
    m_saleTime.reset();
    m_passenger.reset();
    m_orderFlow.reset();
}

PassengerProxy::PassengerProxy(net::NetworkExecutor *executor, IPassengerService *impl,
                               net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void PassengerProxy::getPassengerInfo()
{
    postToNet([](IPassengerService &s) { s.getPassengerInfo(); });
}

void PassengerProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    connect(m_impl, &IPassengerService::passengerListsUpdated, this,
            &IPassengerService::passengerListsUpdated, Qt::QueuedConnection);
    connect(m_impl, &IPassengerService::passengerNotice, this,
            &IPassengerService::passengerNotice, Qt::QueuedConnection);
    connect(m_impl, &IPassengerService::passengerRefreshFinished, this,
            &IPassengerService::passengerRefreshFinished, Qt::QueuedConnection);
    connect(m_impl, &IPassengerService::sessionExpired, this,
            &IPassengerService::sessionExpired, Qt::QueuedConnection);
}

SaleTimeProxy::SaleTimeProxy(net::NetworkExecutor *executor, ISaleTimeService *impl,
                             net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void SaleTimeProxy::queryScName(const QString &staCode, quint64 generation)
{
    postToNet([staCode, generation](ISaleTimeService &s) { s.queryScName(staCode, generation); });
}

void SaleTimeProxy::queryAllCacheSaleTime(quint64 generation)
{
    postToNet([generation](ISaleTimeService &s) { s.queryAllCacheSaleTime(generation); });
}

void SaleTimeProxy::queryLcTime(const QString &staCode, const QString &date, quint64 generation)
{
    postToNet([staCode, date, generation](ISaleTimeService &s) {
        s.queryLcTime(staCode, date, generation);
    });
}

void SaleTimeProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    connect(m_impl, &ISaleTimeService::saleTimeStationsReceived, this,
            &ISaleTimeService::saleTimeStationsReceived, Qt::QueuedConnection);
    connect(m_impl, &ISaleTimeService::saleTimeCatalogReceived, this,
            &ISaleTimeService::saleTimeCatalogReceived, Qt::QueuedConnection);
    connect(m_impl, &ISaleTimeService::relayTimeListReceived, this,
            &ISaleTimeService::relayTimeListReceived, Qt::QueuedConnection);
    connect(m_impl, &ISaleTimeService::saleTimeQueryFailed, this,
            &ISaleTimeService::saleTimeQueryFailed, Qt::QueuedConnection);
}

FrozenTrainProxy::FrozenTrainProxy(net::NetworkExecutor *executor, IFrozenTrainService *impl,
                                   net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
    wireSignals();
}

void FrozenTrainProxy::requestFrozenTrainSnapshot()
{
    postToNet([](IFrozenTrainService &s) { s.requestFrozenTrainSnapshot(); });
}

void FrozenTrainProxy::removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys)
{
    postToNet([trainKeys](IFrozenTrainService &s) { s.removeFrozenTrains(trainKeys); });
}

void FrozenTrainProxy::clearFrozenTrains()
{
    postToNet([](IFrozenTrainService &s) { s.clearFrozenTrains(); });
}

void FrozenTrainProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    connect(m_impl, &IFrozenTrainService::frozenTrainsUpdated, this,
            &IFrozenTrainService::frozenTrainsUpdated, Qt::QueuedConnection);
}


void SupportProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    // 显式逐条 connect：接口或签名改名时编译期报错，不再按字符串签名反射查找。
    connect(m_impl, &ISupportService::wxNotifyReplyReceived, this,
            &ISupportService::wxNotifyReplyReceived, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::wxNotifyStatusReceived, this,
            &ISupportService::wxNotifyStatusReceived, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::webhookReplyReceived, this,
            &ISupportService::webhookReplyReceived, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::updateInfoReceived, this,
            &ISupportService::updateInfoReceived, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::downloadProgressInitialized, this,
            &ISupportService::downloadProgressInitialized, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::downloadFailed, this, &ISupportService::downloadFailed,
            Qt::QueuedConnection);
    connect(m_impl, &ISupportService::downloadFinished, this,
            &ISupportService::downloadFinished, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::downloadProgressUpdated, this,
            &ISupportService::downloadProgressUpdated, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::stationNamesReceived, this,
            &ISupportService::stationNamesReceived, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::stationNamesFetchFailed, this,
            &ISupportService::stationNamesFetchFailed, Qt::QueuedConnection);
    connect(m_impl, &ISupportService::midStationNotificationReady, this,
            &ISupportService::midStationNotificationReady, Qt::QueuedConnection);
}

void LoginProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    connect(m_impl, &ILoginService::loginSucceeded, this, &ILoginService::loginSucceeded,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::logoutSucceeded, this, &ILoginService::logoutSucceeded,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginConfProbed, this, &ILoginService::loginConfProbed,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginProbeFailed, this, &ILoginService::loginProbeFailed,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginProbeRejected, this,
            &ILoginService::loginProbeRejected, Qt::QueuedConnection);
    connect(m_impl, &ILoginService::qrCodeLoginAvailable, this,
            &ILoginService::qrCodeLoginAvailable, Qt::QueuedConnection);
    connect(m_impl, &ILoginService::qrCodeLoadingChanged, this,
            &ILoginService::qrCodeLoadingChanged, Qt::QueuedConnection);
    connect(m_impl, &ILoginService::qrCodeReceived, this, &ILoginService::qrCodeReceived,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::qrCodeStatusChanged, this,
            &ILoginService::qrCodeStatusChanged, Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginStageChanged, this, &ILoginService::loginStageChanged,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginFlowStateChanged, this,
            &ILoginService::loginFlowStateChanged, Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginFlowRejected, this, &ILoginService::loginFlowRejected,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::smsRequestAccepted, this, &ILoginService::smsRequestAccepted,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::smsSendFinished, this, &ILoginService::smsSendFinished,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginCredentialsRejected, this,
            &ILoginService::loginCredentialsRejected, Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginReminderChanged, this,
            &ILoginService::loginReminderChanged, Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginStateLost, this, &ILoginService::loginStateLost,
            Qt::QueuedConnection);
    connect(m_impl, &ILoginService::loginMessage, this, &ILoginService::loginMessage,
            Qt::QueuedConnection);
}

void PayProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    connect(m_impl, &IPayService::paymentPageReady, this, &IPayService::paymentPageReady,
            Qt::QueuedConnection);
    connect(m_impl, &IPayService::paymentStateChanged, this, &IPayService::paymentStateChanged,
            Qt::QueuedConnection);
    connect(m_impl, &IPayService::paymentFinished, this, &IPayService::paymentFinished,
            Qt::QueuedConnection);
}

void QueryProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    connect(m_impl, &IQueryService::ticketAnalysisReady, this,
            &IQueryService::ticketAnalysisReady, Qt::QueuedConnection);
    connect(m_impl, &IQueryService::stopStationResultReceived, this,
            &IQueryService::stopStationResultReceived, Qt::QueuedConnection);
    connect(m_impl, &IQueryService::stopStationFailed, this, &IQueryService::stopStationFailed,
            Qt::QueuedConnection);
    connect(m_impl, &IQueryService::queryFailed, this, &IQueryService::queryFailed,
            Qt::QueuedConnection);
    connect(m_impl, &IQueryService::flowCommandsReady, this, &IQueryService::flowCommandsReady,
            Qt::QueuedConnection);
}

void OrderFlowProxy::wireSignals()
{
    if (m_impl == nullptr) {
        return;
    }
    connect(m_impl, &IOrderFlowService::orderSucceeded, this,
            &IOrderFlowService::orderSucceeded, Qt::QueuedConnection);
    connect(m_impl, &IOrderFlowService::candidateFinished, this,
            &IOrderFlowService::candidateFinished, Qt::QueuedConnection);
    connect(m_impl, &IOrderFlowService::candidateBlocked, this,
            &IOrderFlowService::candidateBlocked, Qt::QueuedConnection);
    connect(m_impl, &IOrderFlowService::existingPendingCandidateOrder, this,
            &IOrderFlowService::existingPendingCandidateOrder, Qt::QueuedConnection);
    connect(m_impl, &IOrderFlowService::flowTerminated, this, &IOrderFlowService::flowTerminated,
            Qt::QueuedConnection);
    connect(m_impl, &IOrderFlowService::ticketedNoticeReady, this,
            &IOrderFlowService::ticketedNoticeReady, Qt::QueuedConnection);
    connect(m_impl, &IOrderFlowService::seatSelectionNotice, this,
            &IOrderFlowService::seatSelectionNotice, Qt::QueuedConnection);
    connect(m_impl, &IOrderFlowService::trainFrozen, this, &IOrderFlowService::trainFrozen,
            Qt::QueuedConnection);
}

} // namespace app
