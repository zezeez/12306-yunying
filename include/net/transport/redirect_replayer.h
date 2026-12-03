#ifndef NET_REDIRECT_REPLAYER_H
#define NET_REDIRECT_REPLAYER_H

#include "net/transport/http_request.h"
#include "net/transport/networkadapter.h"

#include <functional>

namespace net::http {

class RefererPolicy;
class RttTracker;

// 重定向策略：把"3xx 来了怎么重放"从传输层里拆出来。
// 业务 handler 随请求一起存进包装层，重放时无需回查 NetworkAdapter 的表
// （finish() 在回调前就删了表项，旧实现靠回查必然查空）。
class RedirectReplayer
{
public:
    using Resender = std::function<QNetworkReply *(const HttpRequest &,
                                                   const NetworkAdapter::ReplyHandler &)>;

    explicit RedirectReplayer(RttTracker &rtt);

    void setResender(Resender resender);

    // 包一层业务 handler：可重放的 3xx 在传输层同步重放并吞掉本次回调，
    // 最终响应才交给业务层；RTT 条目统一在业务回调之后收口。
    NetworkAdapter::ReplyHandler wrap(const HttpRequest &request,
                                      const NetworkAdapter::ReplyHandler &business) const;

private:
    bool replay(const QUrl &url, const HttpRequest &request,
                const NetworkAdapter::ReplyHandler &business) const;

    RttTracker &m_rtt;
    Resender m_resender;
};

} // namespace net::http

#endif // NET_REDIRECT_REPLAYER_H
