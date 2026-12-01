#ifndef NET_IPAYSERVICE_H
#define NET_IPAYSERVICE_H

#include <QObject>
#include <QUrl>

// 支付域的界面入口：未完成订单查询与候补排队。
//
// 支付表单、网关、公开 IP 等实现细节留在 PayClient；界面只需要这两个触发点
// 和「是否需要打开支付页」这一条信号。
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

signals:
    void paymentPageOpenRequested(const QUrl &url);
};

#endif // NET_IPAYSERVICE_H
