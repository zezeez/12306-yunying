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

signals:
    void paymentPageOpenRequested(const QUrl &url);
};

#endif // NET_IPAYSERVICE_H
