#ifndef NET_QUERYPROTOCOLSTATE_H
#define NET_QUERYPROTOCOLSTATE_H

#include "core/domain/frozentrain.h"

#include <QList>
#include <QString>

#include <functional>
#include <utility>

namespace net {

// 查票与下单两侧共用的协议状态。
//
// 此前它是 NetHelper 的两个成员，被四个域通过 owner 指针间接改写；现在抽成一个
// 独立的值对象，由组合根（NetworkStack）在网络线程里构造并注入给需要的域。
// 谁需要就显式声明依赖，读代码时能一眼看出「这个字段是跨域共享的协议状态」，
// 而不是藏在某个上帝对象里。
class QueryProtocolState
{
public:
    explicit QueryProtocolState(const QString &defaultLeftTicketUrl = QString())
        : m_leftTicketUrl(defaultLeftTicketUrl)
    {
    }

    QueryProtocolState(const QueryProtocolState &) = delete;
    QueryProtocolState &operator=(const QueryProtocolState &) = delete;

    // 余票查询的基础地址。生产者：登录探测 / 查票侧按响应回改。
    // 消费者：查票、经停站、下单侧拼 URL。收敛到访问器后，写入域一眼可见。
    const QString &leftTicketUrl() const { return m_leftTicketUrl; }
    void setLeftTicketUrl(const QString &url) { m_leftTicketUrl = url; }

    // 冻结车次表。生产者：下单侧（orderflowcontroller 在冻结动作里 add）。
    // 消费者：查票侧取 const 引用 + snapshot 注入分析请求。写入口收在下面两个
    // 方法里，避免有人绕过计时器的启动/停止契约直接改表。
    const FrozenTrain &frozenTrain() const { return m_frozenTrain; }

    // 冻结表唯一写入口：表从空变为非空时，经注入的回调启动 net 层计时器。
    void addFrozenTrain(const core::TrainIdentifyKey &trainKey, int seconds)
    {
        if (m_frozenTrain.addFrozenTrain(trainKey, seconds) && m_frozenTimerStarter) {
            m_frozenTimerStarter();
        }
        notifyFrozenChanged();
    }

    // 手动解冻：移除指定车次或清空全表，立即广播最新快照给界面。
    void removeFrozenTrain(const core::TrainIdentifyKey &trainKey)
    {
        m_frozenTrain.removeFrozenTrain(trainKey);
        notifyFrozenChanged();
    }

    void clearFrozenTrains()
    {
        m_frozenTrain.clear();
        notifyFrozenChanged();
    }

    // net 层 1Hz 定时器调用：推进冻结表；返回 false 时调用方应停止计时器。
    // tick() 回填本拍到期的车次：只有集合真正变化（有移除）才广播，
    // 仅剩余秒数递减不再触发全表快照广播（界面倒计时由对话框本地推进）。
    bool tickFrozenTrains()
    {
        QList<core::TrainIdentifyKey> removed;
        const bool more = m_frozenTrain.tick(&removed);
        if (!removed.isEmpty()) {
            notifyFrozenChanged();
        }
        return more;
    }

    void setFrozenTimerStarter(std::function<void()> starter)
    {
        m_frozenTimerStarter = std::move(starter);
    }

    // 冻结表内容变化回调（只在网络线程触发）：由 QueryTicket 订阅并转成跨线程信号。
    void setFrozenChangedNotifier(std::function<void()> notifier)
    {
        m_frozenChangedNotifier = std::move(notifier);
    }

private:
    void notifyFrozenChanged()
    {
        if (m_frozenChangedNotifier) {
            m_frozenChangedNotifier();
        }
    }

    QString m_leftTicketUrl;
    FrozenTrain m_frozenTrain;
    std::function<void()> m_frozenTimerStarter;
    std::function<void()> m_frozenChangedNotifier;
};

} // namespace net

#endif // NET_QUERYPROTOCOLSTATE_H
