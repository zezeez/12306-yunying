#ifndef NET_IPAYSERVICE_H
#define NET_IPAYSERVICE_H

#include "core/payflow/payflow.h"

#include <QObject>
#include <QUrl>
#include <QString>

// 支付域的界面入口：未完成订单查询与候补排队。
//
// 线程契约（评审 M1：此前只有 IQueryService 写了契约，IPayService 完全没有）：
//   * 所有命令入口都是网络线程入口，界面必须经 NetworkExecutor::post() 投递，
//     不允许靠 connect 的 context object 隐式转线程——那会绕过关闭闩锁与
//     beforePostHook。实现入口在 debug 下断言、release 下拒绝跨线程调用。
//   * payState() 是只读观察器，任意线程可读（内部只返回状态机快照）。
//   * 信号以 QueuedConnection 语义跨到界面线程。
//
// 支付表单、网关、公开 IP 等实现细节留在 PayClient；界面只需要这两个触发点
// 和「支付网关页面已就绪 / 支付流程走到了哪一步」这两条事实。
// 订单/候补成功后也不再由对方驱动 payCheckNew 之类的单步请求，而是调用
// 语义完整的入口，由支付状态机自己决定后续步骤。
class IPayService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IPayService() override = default;

    virtual void queryNoCompleteOrder() = 0;
    virtual void cqueryQueue() = 0;
    // T7：GUI 12s 超时后作废在途支付查询轮次并中止活动请求，
    // 让重试可以重新进入支付状态机而不被旧轮占用。
    virtual void cancelManualPayQuery() {}

    // 登录成功后的公网 IP 预热：不属于任何一轮支付，不推进状态机。
    virtual void warmPublicIp() = 0;

    // 订单流/候补流成功后的主动唤起。状态机从对应的「已下单」状态起步，
    // 不再让订单域知道 payCheckNew / cpayOrderInit 这些支付内部步骤。
    virtual void payAfterOrderSucceeded() = 0;
    virtual void payAfterCandidateSucceeded() = 0;

    // 订单流的 initDc 回包拿到重复提交令牌后显式交给支付域。
    // 以前支付域直接读 SessionData::submitTicketInfo.repeatSubmitToken，
    // 而那份数据会被下一轮查询回包整体覆盖；现在令牌有明确的生产者与消费者，
    // 不经共享可变大对象中转。新一轮下单会再注入一次，天然完成换代。
    virtual void setSubmitToken(const QString &token) = 0;

    // 当前支付状态：供界面与测试观察，不让调用方自己维护一份布尔副本。
    virtual core::payflow::PayFlowState payState() const = 0;

signals:
    // 支付网关页面已就绪（服务端返回的表单已落盘成一个可打开的本地页面）。
    // 打开不打开、怎么打开，由界面决定。
    void paymentPageReady(const QUrl &url);

    // 状态推进的事实。网络线程发出，界面侧按 Qt::AutoConnection 接收。
    void paymentStateChanged(core::payflow::PayFlowState state);

    // R2-L6/PAY-H1：一次支付轮的**结局**事实。终态钩子与 NoPage/NoPendingOrder
    // 等"回 PayIdle 不进终态"的分支都发它，界面据此给出可见结果——此前支付失败
    // 只写日志（LogDock 默认隐藏），用户完全无感知。category 是 failureCategoryName()
    // 的文本，state 是本轮最终所处状态。
    void paymentFinished(core::payflow::PayFlowState state, const QString &category,
                         const QString &detail);
};

#endif // NET_IPAYSERVICE_H
