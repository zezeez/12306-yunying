#ifndef NETHELPER_H
#define NETHELPER_H

#include <QObject>
#include <functional>
#include <QtNetwork/QNetworkReply>
#include <QTimer>
#include <QList>
#include <QStringList>
#include <memory>
#include <core/domain/frozentrain.h>
#include "core/orderflow/orderflow.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "core/log/log_bus.h"
#include "core/net/request_params.h"
#include "net/nettypes.h"
#include "net/netevents.h"
#include "net/querytype.h"

class QNetworkReply;

using ReqParam = core::RequestParams;

class OrderFlowImpl;
class IOrderFlowService;
class QueryTicket;
class HttpTransport;
class MidTrainQuery;
class LoginClient;
class ILoginService;
class IQueryService;
class PayClient;
class SupportClient;
class ISupportService;
class IPayService;

class NetHelper : public QObject
{
    Q_OBJECT
public:
    ~NetHelper();
    void netStatInc(enum NETHELPERSTAT stat) { events_->inc(stat); }
    // 日志统一走 core::LogBus，这里只保留一个同名入口给内部调用点用。
    void logMessage(const QString &message);
    core::LogBus *logBus();

private:
    friend class OrderFlowImpl;
    friend class QueryTicket;
class HttpTransport;
class MidTrainQuery;
    friend class LoginClient;
    friend class PayClient;
    friend class SupportClient;
    friend class HttpTransport;

public:
    // 日志总线由界面线程创建、界面线程持有：NetHelper 只存引用，绝不跨线程析构。
    explicit NetHelper(core::LogBus &logBus, QObject *parent = nullptr);
    NetHelper(const NetHelper &) Q_DECL_EQ_DELETE;
    NetHelper &operator=(const NetHelper rhs) Q_DECL_EQ_DELETE;

    // 订单/候补服务。NetHelper 只负责传输与协议，具体流程在 OrderFlowImpl 里，
    // 需要直接驱动流程的地方（主窗口、登录流程）从这里取，不再经过一层转发方法。
    IOrderFlowService *orderFlowService() const;
    // 支撑域（更新/下载/IP 归属/微信/车站名）由 SupportClient 实现，界面只拿到接口。
    ISupportService *support() const;
    // 登录域与支付域同理：实现全在 LoginClient / PayClient，NetHelper 不再转发。
    ILoginService *login() const;
    // 支付域同样以接口对外，支付表单与网关不给界面看。
    IPayService *pay() const;
    // 查票域：余票、车站票、经停、乘车人、起售/临客时刻都在 QueryTicket 里。
    IQueryService *query() const;
    // 传输层（请求发送、重定向、RTT 统计）单独成类，NetHelper 只是持有它。
    HttpTransport &http() { return *http_; }
    // 跨域事件总线（消息框、统计、连接质量、登录失效、各类提醒）。
    NetEvents *events() const { return events_; }
    // 把一次网络域操作投递到 NetHelper 所在线程；当前线程已是网络线程时直接执行。
    void post(std::function<void()> fn);
    // 关停：停定时器 → 取消在途请求 → 按协议对象 → 事件总线的顺序销毁。
    // 幂等；析构函数会兜底调用一次。
    void shutdown();
    // 车站监控（中间站提醒）的唯一入口：界面传值、这里在网络线程里装配并启动，
    // 不再把 MidTrainQuery 对象本身暴露给界面（它含有定时器与可变队列）。
    void restartMidStationQuery(const QList<QString> &selectedTrainList,
                                const QMap<QString, QString> &trainNoMap,
                                const QList<QString> &selectedSeatType,
                                int passengerCount);
    MidTrainQuery &midStationQuery() { return *midTrain; }


    SessionData &sessionData()
    {
        return sessionData_;
    }

private:
    // ---- 状态区：只有 NetHelper 自己与两个 friend（OrderFlowImpl / QueryTicket）能碰 ----
    // 这些成员此前是 public，界面与协议实现都能直接改写它们；现在按域收回，
    // 谁拥有状态就由谁负责初始化与清理。订单/候补流程自己的状态（状态机、计时器、
    // 排队等待信息、选择快照）已经搬进 OrderFlowImpl，这里不再保留。
    // 只前置声明、用指针持有：nethelper.h 是界面唯一可见的 net 头，
    // 把传输层/中间站查询的实现头传递包含进来，界面就等于拿到了它们的接口。
    std::unique_ptr<HttpTransport> http_;
    SessionData sessionData_;
    OrderFlowImpl *orderFlowImpl = nullptr;
    IQueryService *queryTicketImpl = nullptr;
    ILoginService *loginClient = nullptr;
    PayClient *payClient = nullptr;
    SupportClient *supportClient = nullptr;
    NetEvents *events_ = nullptr;

    core::LogBus &m_logBus;
    // 查票与下单两侧共用的协议状态：queryLeftTicketUrl 由 login/conf 与查询响应改写。
    FrozenTrain frozenTrain;
    QString queryLeftTicketUrl;
    QTimer *keepLoginTimer;
    bool m_shutdown = false;


    std::unique_ptr<MidTrainQuery> midTrain;
};

#endif // NETHELPER_H
