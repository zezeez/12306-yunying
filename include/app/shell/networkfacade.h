#ifndef APP_SHELL_NETWORKFACADE_H
#define APP_SHELL_NETWORKFACADE_H

#include <QMetaMethod>
#include <QObject>
#include <atomic>
#include <functional>
#include <memory>
#include <utility>

#include "net/common/netmetrics.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/iorderflowservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/isupportservice.h"
#include "net/transport/networkexecutor.h"

class QUrl;
class StationDirectory;
struct SubmitTicketDraft;
struct CandidateDateInfo;
class NetMetrics;
namespace core { class LogBus; }
namespace net { class NetworkStack; }

namespace app {

// 界面侧网络门面（P2-6）：把原来直接交给 MainWindow 的五个裸网络域接口指针
// 收口为同接口的 GUI 线程代理，CDN 八个操作则由 CdnFacade 收口。
//
// 代理本身是 QObject、属于界面线程，实现 I*Service 契约：
//   * 所有命令入口按值冻结参数，经 NetworkExecutor::post 投递到网络线程；
//   * 投递前与网络线程执行前都用 shared_ptr<atomic<bool>> 存活令牌判活，
//     绝不跨线程传递 QPointer 或裸网络对象；
//   * 网络侧信号以 QueuedConnection 转发到代理的同类信号，界面只 connect 代理。
// 于是「只能 post 到网络线程、先判断是否仍存活」由类型与机制保证，
// 而不是靠每个调用点自觉。
template <typename Interface>
class ServiceProxy : public Interface
{
protected:
    ServiceProxy(net::NetworkExecutor *executor, Interface *impl,
                 net::AliveToken alive, QObject *parent)
        : Interface(parent)
        , m_executor(executor)
        , m_impl(impl)
        , m_alive(std::move(alive))
    {
        forwardSignals();
    }

    // 所有命令入口统一经此投递：界面线程判活 → 网络线程执行前再判活。
    template <typename Fn>
    void postToNet(Fn fn)
    {
        if (!m_alive->load(std::memory_order_acquire) || m_executor == nullptr) {
            return;
        }
        Interface *impl = m_impl;
        const net::AliveToken alive = m_alive;
        m_executor->post([alive, impl, fn = std::move(fn)]() {
            if (alive->load(std::memory_order_acquire) && impl != nullptr) {
                fn(*impl);
            }
        });
    }

    // 只读原子状态观察器：网络侧状态机为原子量，存活时可直接读。
    bool isAlive() const { return m_alive->load(std::memory_order_acquire) && m_impl != nullptr; }

    net::NetworkExecutor *m_executor;
    Interface *m_impl;
    net::AliveToken m_alive;

private:
    // 代理与真实实现继承同一接口，信号签名一致；按签名把实现的信号
    // 以 QueuedConnection 转发到代理，界面从此只连接代理。
    void forwardSignals()
    {
        if (m_impl == nullptr) {
            return;
        }
        const QMetaObject *src = m_impl->metaObject();
        const QMetaObject *dst = this->metaObject();
        // 从接口自身的方法区间起遍历，不从 src->methodOffset() 起：
        // 真实网络实现继承带 Q_OBJECT 的接口且自身没有 Q_OBJECT，其 metaObject()
        // 就是接口的 staticMetaObject，methodOffset()==methodCount()，从 offset
        // 开始会一条信号都遍历不到（登录探测、站名目录、二维码全部回不到界面）。
        for (int i = dst->methodOffset(); i < dst->methodCount(); ++i) {
            const QMetaMethod target = dst->method(i);
            if (target.methodType() != QMetaMethod::Signal) {
                continue;
            }
            const int sourceIndex = src->indexOfSignal(target.methodSignature());
            if (sourceIndex >= 0) {
                QObject::connect(m_impl, src->method(sourceIndex), this, target,
                                 Qt::QueuedConnection);
            }
        }
    }
};

class SupportProxy : public ServiceProxy<ISupportService>
{
public:
    SupportProxy(net::NetworkExecutor *executor, ISupportService *impl,
                 net::AliveToken alive, QObject *parent = nullptr);
    void checkUpdate() override;
    void downloadFile(const QString &fileUrl, quint64 roundId) override;
    void cancelDownload() override;
    void sendWxNotify(const QString &sendKey, const QString &msg, quint64 requestId) override;
    void queryWxNotifyStatus(const QString &pushId, const QString &readKey,
                             quint64 requestId) override;
};

class LoginProxy : public ServiceProxy<ILoginService>
{
public:
    LoginProxy(net::NetworkExecutor *executor, ILoginService *impl,
               net::AliveToken alive, QObject *parent = nullptr);
    void initLoginCookie() override;
    void getLoginConf() override;
    void onLogin() override;
    void onSmsVerificationLogin(const QString &verification_code) override;
    void createQrCode() override;
    void pauseQrPolling() override;
    void resumeQrPolling() override;
    void exitQrPolling() override;
    void sendSmsRequest(const QString &idCardNumTail) override;
    void exitSmsWaiting() override;
    void logout() override;
    void reportSessionLost() override;
    core::loginflow::LoginFlowState loginFlowState() const override;
};

class PayProxy : public ServiceProxy<IPayService>
{
public:
    PayProxy(net::NetworkExecutor *executor, IPayService *impl,
             net::AliveToken alive, QObject *parent = nullptr);
    void queryNoCompleteOrder() override;
    void cqueryQueue() override;
    void cancelManualPayQuery() override;
    void warmPublicIp() override;
    void payAfterOrderSucceeded() override;
    void payAfterCandidateSucceeded() override;
    void setSubmitToken(const QString &token) override;
    core::payflow::PayFlowState payState() const override;
};

class QueryProxy : public ServiceProxy<IQueryService>
{
public:
    QueryProxy(net::NetworkExecutor *executor, IQueryService *impl,
               net::AliveToken alive, QObject *parent = nullptr);
    void leftTicketInit() override;
    void preconnectTicketHost() override;
    void queryTicket(const core::analysis::AnalysisRequest &input) override;
    bool tryBeginTicketQuery() override;
    void cancelTicketQuery() override;
    bool isTicketQueryInFlight() const override;
    void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType) override;
    void getPassengerInfo() override;
    void installStationDirectory(const StationDirectory &dir) override;
    QString stationCode(const QString &stationName) const override;
    void queryScName(const QString &staCode, quint64 generation) override;
    void queryAllCacheSaleTime(quint64 generation) override;
    void queryLcTime(const QString &staCode, const QString &date,
                     quint64 generation) override;
    void restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                const QMap<QString, QString> &trainNoMap,
                                const QList<QString> &selectedSeatType,
                                int passengerCount) override;
    void requestFrozenTrainSnapshot() override;
    void removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys) override;
    void clearFrozenTrains() override;
};

class OrderFlowProxy : public ServiceProxy<IOrderFlowService>
{
public:
    OrderFlowProxy(net::NetworkExecutor *executor, IOrderFlowService *impl,
                   net::AliveToken alive, QObject *parent = nullptr);
    void setSelectedPassengerNames(const QStringList &names) override;
    void setSelectedPassengerItems(const QList<core::Passenger> &items) override;
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<core::TrainIdentifyKey> &selectedTrains) override;
    void stopTicketFlows() override;
    void submitFromQuery(const SubmitTicketDraft &draft, QChar seatType,
                         const QString &seats, int bedLow, int bedMiddle, int bedHigh) override;
    void addCandidateSeatType(QChar code) override;
    void candidateEntry(const CandidateDateInfo &dInfo) override;
    core::orderflow::OrderFlowState orderState() const override;
    core::orderflow::CandidateFlowState candidateState() const override;
    bool isBusy() const override;
};

// 组合根构造的界面侧门面：获取五个代理与存活令牌，不向界面暴露 NetworkStack*。
class NetworkFacade : public QObject
{
    Q_OBJECT
public:
    NetworkFacade(net::NetworkExecutor *executor, ISupportService *support,
                  ILoginService *login, IPayService *pay, IQueryService *query,
                  IOrderFlowService *orderFlow, net::AliveToken alive,
                  QObject *parent = nullptr);

    void shutdown();

    ISupportService *support() const { return m_support.get(); }
    ILoginService *login() const { return m_login.get(); }
    IPayService *pay() const { return m_pay.get(); }
    IQueryService *query() const { return m_query.get(); }
    IOrderFlowService *orderFlow() const { return m_orderFlow.get(); }
    const net::AliveToken &aliveToken() const { return m_alive; }

private:
    net::AliveToken m_alive;
    std::unique_ptr<SupportProxy> m_support;
    std::unique_ptr<LoginProxy> m_login;
    std::unique_ptr<PayProxy> m_pay;
    std::unique_ptr<QueryProxy> m_query;
    std::unique_ptr<OrderFlowProxy> m_orderFlow;
};

} // namespace app

#endif // APP_SHELL_NETWORKFACADE_H
