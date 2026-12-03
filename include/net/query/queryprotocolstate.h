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
        : leftTicketUrl(defaultLeftTicketUrl)
    {
    }

    QueryProtocolState(const QueryProtocolState &) = delete;
    QueryProtocolState &operator=(const QueryProtocolState &) = delete;

    // 余票查询的基础地址：login/conf 探测会改写它，查票自己也会按响应回改。
    QString leftTicketUrl;

    // 冻结车次表：查票侧写入，下单侧查询。
    FrozenTrain frozenTrain;
};

} // namespace net

#endif // NET_QUERYPROTOCOLSTATE_H
