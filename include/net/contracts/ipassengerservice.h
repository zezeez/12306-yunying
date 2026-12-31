#ifndef NET_IPASSENGERSERVICE_H
#define NET_IPASSENGERSERVICE_H

#include <QList>
#include <QObject>

#include "core/domain/passenger.h"
#include "core/protocol/feedback.h"

// 乘车人名册子域对界面的唯一接口：刷新账号名册，以及名册/提示/会话事实信号。
//
// 从 IQueryService 拆出的第四个子域：乘车人刷新只读不写查票主状态，且它依赖
// 订单流的选中快照与下单令牌（由组合根注入回调），与余票查询的变化原因不同。
//
// 线程契约：getPassengerInfo 只能在网络线程执行，界面经 NetworkExecutor::post()
// 投递；四条信号在网络线程 emit，载荷是 core 值类型，界面用 QueuedConnection 接收。
class IPassengerService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IPassengerService() override = default;

    // 拉取账号乘车人名册：登录后、下单前各拉一次，刷新按钮也走这里。
    virtual void getPassengerInfo() = 0;

signals:
    // 乘车人发结构化值对象（姓名+证件号+票种身份），不再发拼出来的展示串。
    // 界面据此用 Passenger::operator== 判定"同一人"，同名成人/学生互不混淆；
    // 展示串由 Passenger::displayName() 统一生成。sessionData 里仍是同一批资料。
    void passengerListsUpdated(const QList<core::Passenger> &selected,
                               const QList<core::Passenger> &unselected);
    // 非查询轮的提示（如乘车人列表 notify_for_gat、刷新失败原因），只展示，
    // 不影响查询状态。
    void passengerNotice(const core::FeedbackMessage &message);
    // 乘车人刷新终态：无论成功/失败/空态都发一次，界面据此解除刷新按钮忙碌态。
    void passengerRefreshFinished(bool ok);
    // 乘车人刷新过程发现登录态已失效：事实，是否停抓票、要不要收起乘车人窗口
    // 由 app 层决定。
    void sessionExpired();
};

#endif // NET_IPASSENGERSERVICE_H
