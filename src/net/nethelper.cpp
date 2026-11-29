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

NetHelper::NetHelper(QObject *parent) : QObject(parent), http_(*this)
{
    events_ = new NetEvents(this);

#ifdef HAS_CDN
    connect(&cdn, &Cdn::logMessage, this, &NetHelper::logMessage);
    connect(&cdn, &Cdn::availableCdnCountChanged,
            events_, &NetEvents::cdnAvailabilityUpdated);
#endif

    queryLeftTicketUrl = _(QUERYTICKETBASEURL);

    keepLoginTimer = new QTimer;
    connect(keepLoginTimer, &QTimer::timeout, this, [this]() { loginClient->keepLogin(); });
    keepLoginTimer->setInterval(5 * 60 * 1000);
    orderFlowImpl = new OrderFlowImpl(*this);
    queryTicketImpl = new QueryTicket(*this, sessionData_, AppConfig::instance().data());
    loginClient = new LoginClient(*this);
    payClient = new PayClient(*this);
    supportClient = new SupportClient(*this);
    connect(&frozenTrain, &FrozenTrain::frozenChanged, events_, &NetEvents::frozenTrainChanged);
    midTrain.setOwner(this);
}

void NetHelper::post(std::function<void()> fn)
{
    if (QThread::currentThread() == thread()) {
        fn();
        return;
    }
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
