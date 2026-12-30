#include "app/shell/networkfacade.h"

#include "core/domain/station_directory.h"

#include <utility>

namespace app {

SupportProxy::SupportProxy(net::NetworkExecutor *executor, ISupportService *impl,
                           net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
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

LoginProxy::LoginProxy(net::NetworkExecutor *executor, ILoginService *impl,
                       net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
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

void QueryProxy::getPassengerInfo()
{
    postToNet([](IQueryService &s) { s.getPassengerInfo(); });
}

void QueryProxy::installStationDirectory(const StationDirectory &dir)
{
    postToNet([dir](IQueryService &s) { s.installStationDirectory(dir); });
}

QString QueryProxy::stationCode(const QString &stationName) const
{
    // 真实实现要求网络线程，界面侧不直接查询车站码；保留契约返回空串。
    Q_UNUSED(stationName);
    return QString();
}

void QueryProxy::queryScName(const QString &staCode, quint64 generation)
{
    postToNet([staCode, generation](IQueryService &s) { s.queryScName(staCode, generation); });
}

void QueryProxy::queryAllCacheSaleTime(quint64 generation)
{
    postToNet([generation](IQueryService &s) { s.queryAllCacheSaleTime(generation); });
}

void QueryProxy::queryLcTime(const QString &staCode, const QString &date, quint64 generation)
{
    postToNet([staCode, date, generation](IQueryService &s) {
        s.queryLcTime(staCode, date, generation);
    });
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

void QueryProxy::requestFrozenTrainSnapshot()
{
    postToNet([](IQueryService &s) { s.requestFrozenTrainSnapshot(); });
}

void QueryProxy::removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys)
{
    postToNet([trainKeys](IQueryService &s) { s.removeFrozenTrains(trainKeys); });
}

void QueryProxy::clearFrozenTrains()
{
    postToNet([](IQueryService &s) { s.clearFrozenTrains(); });
}

OrderFlowProxy::OrderFlowProxy(net::NetworkExecutor *executor, IOrderFlowService *impl,
                               net::AliveToken alive, QObject *parent)
    : ServiceProxy(executor, impl, std::move(alive), parent)
{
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
                             IOrderFlowService *orderFlow, net::AliveToken alive,
                             QObject *parent)
    : QObject(parent)
    , m_alive(std::move(alive))
    , m_support(std::make_unique<SupportProxy>(executor, support, m_alive, this))
    , m_login(std::make_unique<LoginProxy>(executor, login, m_alive, this))
    , m_pay(std::make_unique<PayProxy>(executor, pay, m_alive, this))
    , m_query(std::make_unique<QueryProxy>(executor, query, m_alive, this))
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
    m_orderFlow.reset();
}

} // namespace app
