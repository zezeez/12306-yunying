#include "net/nethelper.h"
#include "net/loginclient.h"
#include "net/payclient.h"
#include "net/supportclient.h"
#include "core/domain/literals.h"
#include "net/orderflow/orderflowimpl.h"
#include "net/query/queryticket.h"
#include "net/httptransport.h"
#include "net/midstation.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "12306.h"
#include <QDebug>
#include <QTimer>
#include <QThread>

using namespace core::orderflow;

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
    : QObject(parent), http_(new HttpTransport(*this)), m_logBus(logBus)
{
    events_ = new NetEvents(this);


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
    midTrain.reset(new MidTrainQuery);
    midTrain->setOwner(this);
}

void NetHelper::post(std::function<void()> fn)
{
    if (m_shutdown) {
        // 关停之后协议对象已经 delete：排队进来的工作单元只会踩空指针。
        qWarning() << "post() after shutdown ignored";
        return;
    }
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

void NetHelper::restartMidStationQuery(const QList<QString> &selectedTrainList,
                                      const QMap<QString, QString> &trainNoMap,
                                      const QList<QString> &selectedSeatType,
                                      int passengerCount)
{
    // 必须在网络线程执行：MidTrainQuery 内部有定时器，跨线程启动会失败。
    Q_ASSERT(QThread::currentThread() == thread());
    if (!midTrain) {
        return;
    }
    if (!midTrain->isEmpty()) {
        midTrain->clear();
    }
    midTrain->initTrain(selectedTrainList, trainNoMap, selectedSeatType, passengerCount);
    midTrain->start();
}

void NetHelper::logMessage(const QString &message)
{
    m_logBus.post(message);
}

core::LogBus *NetHelper::logBus()
{
    return &m_logBus;
}




void NetHelper::shutdown()
{
    if (m_shutdown) {
        return;
    }
    m_shutdown = true;

    // 1) 先停外部驱动源：保活定时器、中间站定时器。
    if (keepLoginTimer) {
        keepLoginTimer->stop();
    }
    if (midTrain) {
        midTrain->stop();
    }

    // 2) 取消在途请求：之后的 finished 不会再回调协议对象。
    if (http_) {
        http_->abortAll();
    }

    // 3) 再按“消费者 → 生产者”的顺序销毁协议对象。
    //    这里显式 delete 而不是依赖 QObject 父子析构：父子析构发生在
    //    http_ 之后，lambda 捕获的 this 已经是悬空的。
    delete queryTicketImpl;
    queryTicketImpl = nullptr;
    delete orderFlowImpl;
    orderFlowImpl = nullptr;
    delete loginClient;
    loginClient = nullptr;
    delete payClient;
    payClient = nullptr;
    delete supportClient;
    supportClient = nullptr;
    delete events_;
    events_ = nullptr;
    delete keepLoginTimer;
    keepLoginTimer = nullptr;

    // 4) 传输层与中间站查询最后销毁：它们的回调都捕获了上面的协议对象。
    http_.reset();
    midTrain.reset();
}

NetHelper::~NetHelper()
{
    shutdown();
}
