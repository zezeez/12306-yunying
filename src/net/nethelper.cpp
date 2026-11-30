#include "net/nethelper.h"
#include "net/loginclient.h"
#include "net/payclient.h"
#include "net/supportclient.h"
#include "core/domain/literals.h"
#include "net/orderflow/orderflowimpl.h"
#include "net/query/queryticket.h"
#include "core/data/appdata.h"
#include "12306.h"
#include <QTimer>
#include <QThread>

using namespace app;

IOrderFlowService *NetHelper::orderFlowService() const
{
    return orderFlowImpl;
}

ILoginService *NetHelper::login() const
{
    return loginClient;
}

IQueryService *NetHelper::query() const
{
    return queryTicketImpl;
}

// 支撑域与支付域的实现对象在这里保住具体类型，界面只看到接口。
ISupportService *NetHelper::support() const
{
    return supportClient;
}

IPayService *NetHelper::pay() const
{
    return payClient;
}

NetHelper::NetHelper(core::LogBus &logBus, QObject *parent)
    : QObject(parent), http_(*this), m_logBus(logBus)
{
    events_ = new NetEvents(this);

#ifdef HAS_CDN
    connect(&cdn, &Cdn::logMessage, this, &NetHelper::logMessage);
    connect(&cdn, &Cdn::availableCdnCountChanged,
            events_, &NetEvents::cdnAvailabilityUpdated);
#endif

    queryLeftTicketUrl = _(QUERYTICKETBASEURL);

    keepLoginTimer = new QTimer;
    connect(keepLoginTimer, &QTimer::timeout, this, [this]() { static_cast<LoginClient *>(loginClient)->keepLogin(); });
    keepLoginTimer->setInterval(5 * 60 * 1000);
    orderFlowImpl = new OrderFlowImpl(*this);
    queryTicketImpl = new QueryTicket(*this, sessionData_);
    loginClient = new LoginClient(*this);
    payClient = new PayClient(*this);
    supportClient = new SupportClient(*this);
    connect(&frozenTrain, &FrozenTrain::frozenChanged, events_, &NetEvents::frozenTrainChanged);
    midTrain.setOwner(this);
}

void NetHelper::post(std::function<void()> fn)
{
    if (QThread::currentThread() == thread()) {
        // 已经在网络线程：调用方就是网络侧任务，配置快照与它读的是同一份，无需再发布。
        fn();
        return;
    }
    // 投递前发布一份新快照：界面线程在此把活配置深拷贝成不可变对象，网络线程只读快照。
    // 之后界面改的是活对象，两边不再共享同一份数据，跨线程读写同一对象的竞争消失。
    AppConfig::instance().publish();
    QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
}

void NetHelper::logMessage(const QString &message)
{
    m_logBus.post(message);
}

core::LogBus *NetHelper::logBus()
{
    return &m_logBus;
}

bool NetHelper::isOrderFlow(app::OrderFlowState state) const
{
    return orderFlowImpl->isOrderFlow(state);
}

bool NetHelper::isCandidateFlow(app::CandidateFlowState state) const
{
    return orderFlowImpl->isCandidateFlow(state);
}



NetHelper::~NetHelper()
{
    delete queryTicketImpl;
    delete orderFlowImpl;
    delete keepLoginTimer;
}
