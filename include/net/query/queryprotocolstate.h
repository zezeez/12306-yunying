#ifndef NET_QUERYPROTOCOLSTATE_H
#define NET_QUERYPROTOCOLSTATE_H

#include "core/domain/frozentrain.h"

#include <QString>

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
    // 消费者：查票侧取 snapshot 注入分析请求。旧注释把方向写反了，按它改代码
    // 就会写出竞态——生产者/消费者以此为准。
    const FrozenTrain &frozenTrain() const { return m_frozenTrain; }
    // 仅下单侧在冻结动作里调用；查票侧只读 snapshot()。
    FrozenTrain &mutableFrozenTrain() { return m_frozenTrain; }

private:
    QString m_leftTicketUrl;
    FrozenTrain m_frozenTrain;
};

} // namespace net

#endif // NET_QUERYPROTOCOLSTATE_H
