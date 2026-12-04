#ifndef NET_IPAYSERVICE_H
#define NET_IPAYSERVICE_H

#include <QObject>
#include <QUrl>
#include <QString>

// 支付域的界面入口：未完成订单查询与候补排队。
//
// 支付表单、网关、公开 IP 等实现细节留在 PayClient；界面只需要这两个触发点
// 和「支付网关页面已就绪」这一条事实。
class IPayService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IPayService() override = default;

    virtual void queryNoCompleteOrder() = 0;
    virtual void cqueryQueue() = 0;

    // 订单流需要的支付动作：抢票成功后取公网 IP 并进入支付检查，候补成功后走
    // 候补支付初始化。界面不直接调用它们，但订单流只认接口，所以必须在这里声明。
    virtual void getMyPublicIp() = 0;
    virtual void payCheckNew() = 0;
    virtual void cpayOrderInit() = 0;

    // 订单流的 initDc 回包拿到重复提交令牌后显式交给支付域。
    // 以前支付域直接读 SessionData::submitTicketInfo.repeatSubmitToken，
    // 而那份数据会被下一轮查询回包整体覆盖；现在令牌有明确的生产者与消费者，
    // 不经共享可变大对象中转。新一轮下单会再注入一次，天然完成换代。
    virtual void setSubmitToken(const QString &token) = 0;

signals:
    // 支付网关页面已就绪（服务端返回的表单已落盘成一个可打开的本地页面）。
    // 打开不打开、怎么打开，由界面决定。
    void paymentPageReady(const QUrl &url);
};

#endif // NET_IPAYSERVICE_H
