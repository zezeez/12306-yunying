#include "net/networkstack.h"

#include "net/transport/httptransport.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/isupportservice.h"
#include "net/login/loginclient.h"
#include "net/query/midstation.h"
#include "net/transport/networkexecutor.h"
#include "net/query/queryprotocolstate.h"
#include "net/common/netmetrics.h"
#include "net/orderflow/orderflowimpl.h"
#include "net/pay/payclient.h"
#include "net/query/queryticket.h"
#include "net/support/supportclient.h"
#include "net/transport/tempfileregistry.h"

#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"
#include "net/common/endpoints.h"

#include <QDebug>
#include <QMetaObject>
#include <QThread>

namespace net {

NetworkStack::NetworkStack(core::LogBus &logBus, net::PresentationMessages messages,
                           QObject *parent)
    : QObject(parent)
    , m_logBus(logBus)
    , m_messages(std::move(messages))
{
    // 构造顺序即依赖顺序：状态 → 指标 → 传输 → 查票 → 支撑 → 支付 → 登录 → 订单流。
    // 订单流门面依赖 login/query/pay 三个接口，所以必须最后建。
    m_executor.reset(new NetworkExecutor(&m_logBus, this));
    // 跨线程投递前的准备由组合根装配：界面线程发命令时按版本把活配置发布成只读快照。
    // 调度器只认一个 std::function，不认识 AppConfig；钩子只在调用方（界面）线程执行，
    // 恰好满足"活配置只能由界面线程读写"的约束。AppConfig 单例已在 main() 的界面线程构造。
    m_executor->setBeforePostHook([]() { AppConfig::instance().ensureFresh(); });
    m_state.reset(new QueryProtocolState(_(QUERYTICKETBASEURL)));
    m_session.reset(new SessionData);
    m_tempFiles.reset(new TempFileRegistry);
    m_metrics.reset(new NetMetrics(this));

    m_http.reset(new HttpTransport(*m_metrics, m_logBus));

    // 查票域需要两个兄弟域的动作，用回调注入而不是反向指针：
    // 「拉车站名文件」「发布车站名正文」属于支撑域，「取当前选中的乘车人姓名」
    // 属于订单流的选择快照。
    m_query.reset(new QueryTicket(
        *m_http, *m_metrics, m_logBus, *m_session, *m_state,
        [this]() {
            if (m_support) {
                m_support->getStationNameTxt();
            }
        },
        [this](const QByteArray &data) {
            if (m_support) {
                m_support->publishStationNames(data);
            }
        },
        [this]() -> QStringList {
            return m_orderFlow ? m_orderFlow->grabSelectionNames() : QStringList();
        }));

    m_support.reset(new SupportClient(*m_http, *m_metrics, m_logBus, *m_session));
    m_pay.reset(new PayClient(*m_http, *m_metrics, m_logBus, *m_tempFiles));
    m_login.reset(new LoginClient(*m_http, *m_metrics, m_logBus, *m_session, *m_state));
    m_orderFlow.reset(new OrderFlowService(*m_http, *m_metrics, m_logBus, *m_session, *m_state,
                                           *m_login, *m_query, *m_pay, m_messages));
    m_midTrain.reset(new MidTrainQuery(
        *m_http, *m_metrics, m_logBus, *m_session, *m_state,
        [this](const QString &title, const QString &message,
               const QString &icon, const QString &url) {
            if (m_support) {
                m_support->publishNotification(title, message, icon, url);
            }
        },
        m_messages.midStationMessage));

    // 令牌的单向通道：订单流是唯一生产者，查票/支付是消费者。
    // 用弱连接读订单流的本轮令牌，查票域不再直接持有 SessionData 的提交暂存。
    m_query->setSubmitTokenProvider([this]() -> QString {
        return m_orderFlow ? m_orderFlow->orderRuntime().repeatSubmitToken : QString();
    });

    // 经停查询的执行者就位后再把入口交给查票域。
    m_query->setMidStationRestarter([this](const QList<core::TrainIdentifyKey> &selectedTrains,
                                           const QMap<QString, QString> &trainNoMap,
                                           const QList<QString> &selectedSeatType,
                                           int passengerCount) {
        restartMidStationQuery(selectedTrains, trainNoMap, selectedSeatType, passengerCount);
    });

    // 冻结车次只保留网络线程这一份权威状态（SelectionContext 在回包分析时
    // 由 QueryTicket 填入）。界面不再维护镜像，因此没有需要同步的信号。

    wireDomainCollaboration();
}

NetworkStack::~NetworkStack()
{
    shutdown();
}

IOrderFlowService *NetworkStack::orderFlowService() const
{
    return m_orderFlow.get();
}

IQueryService *NetworkStack::query() const
{
    return m_query.get();
}

ILoginService *NetworkStack::login() const
{
    return m_login.get();
}

IPayService *NetworkStack::pay() const
{
    return m_pay.get();
}

ISupportService *NetworkStack::support() const
{
    return m_support.get();
}

void NetworkStack::wireDomainCollaboration()
{
    // 登录成功 → 拉乘车人、取公网 IP、初始化余票接口。
    // 过去这三步写在 LoginClient::loginSuccess() 里，登录域因此认识查票域和支付域。
    connect(m_login.get(), &ILoginService::loginSucceeded, this, [this]() {
        m_query->getPassengerInfo();
        m_pay->warmPublicIp();
        m_query->leftTicketInit();
    });

    // 车站目录由支撑域下载并解析：查票域自己装码表，app 只拿同一份值装 completer。
    // 不再让界面解析原始正文后调 installStationDirectory 反向写回 net。
    connect(m_support.get(), &ISupportService::stationNamesReceived, this,
            [this](const StationDirectory &dir) {
                m_query->installStationDirectory(dir);
            },
            Qt::QueuedConnection);

    // 登录态失效 → 若有流程在跑就先按失败收尾。
    // 停抓票由 app 层监听 loginStateLost 自行做幂等停止；conf 重探由
    // LoginClient 自己按状态机决定是否进行，网络层不再重复驱动登录流程。
    connect(m_login.get(), &ILoginService::loginStateLost, this, [this]() {
        if (m_orderFlow && m_orderFlow->isBusy()) {
            if (m_orderFlow->orderState() != core::orderflow::OrderFlowIdle) {
                m_orderFlow->handleError();
            }
        }
    });
}

void NetworkStack::restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                          const QMap<QString, QString> &trainNoMap,
                                          const QList<QString> &selectedSeatType,
                                          int passengerCount)
{
    // 网络线程入口：调用方（QueryPresenter）已经通过 NetworkExecutor::post()
    // 投递。这里不再自我转线程——那会让接口同时存在"可直接调"和"必须投递"
    // 两种理解。跨线程直接调用是编程错误，拒绝执行并留下可见日志。
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("经停查询入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (!m_midTrain) {
        return;
    }
    MidStationSelection selection;
    selection.trains = selectedTrains;
    selection.trainNoMap = trainNoMap;
    selection.seatTypes = selectedSeatType;
    selection.passengerCount = passengerCount;
    // 配置、清上一轮、启动收进一次调用；调用方不再需要判断残留。
    m_midTrain->start(selection);
}

void NetworkStack::shutdown()
{
    // 销毁 QNetworkAccessManager / CookieJar / QTimer 必须在对象所属线程。
    // 与 restartMidStationQuery 保持同一套运行时校正：release 下 Q_ASSERT
    // 会被裁掉，不能靠"调用点恰好正确"。
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this]() { shutdown(); },
                                  Qt::BlockingQueuedConnection);
        return;
    }
    if (m_shutdown) {
        return;
    }
    m_shutdown = true;
    if (m_executor) {
        m_executor->markShutdown();
    }

    // 1) 先停外部驱动源：中转查询定时器（登录保活定时器现在归 LoginClient 自己）。
    if (m_midTrain) {
        m_midTrain->stop();
    }

    // 2) 取消在途请求：之后的 finished 不会再回调协议对象。
    if (m_http) {
        m_http->abortAll();
    }

    // 3) 按「消费者 → 生产者」的顺序销毁协议对象。
    //    显式 reset 而不是依赖 QObject 父子析构：父子析构发生在传输层之后，
    //    lambda 捕获的 this 已经是悬空的。
    m_query.reset();
    m_orderFlow.reset();
    m_login.reset();
    m_pay.reset();
    m_support.reset();

    // 4) 传输层与中间站查询最后销毁：它们的回调都捕获了上面的协议对象。
    m_midTrain.reset();
    m_http.reset();
    m_tempFiles.reset();
    m_session.reset();
    m_state.reset();
    m_metrics.reset();
    m_executor.reset();
}

} // namespace net
