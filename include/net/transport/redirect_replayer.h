#ifndef NET_REDIRECT_REPLAYER_H
#define NET_REDIRECT_REPLAYER_H

#include "net/transport/http_request.h"
#include "net/transport/networkadapter.h"

#include <functional>

// 前置声明必须放在全局作用域：若写在 namespace net::http 内部，
// 会生成 net::http::core，把本文件里的 core::LogBus 指向一个空壳，
// 同时遮蔽掉全局 ::core（同文件里的 core::isRedirectStatus 等函数也会一起失效）。
namespace core {
class LogBus;
bool isAllowedRedirectTarget(const QUrl &url);
}

namespace net::http {

class RefererPolicy;
class RttTracker;

// 重定向策略：把"3xx 来了怎么重放"从传输层里拆出来。
// 业务 handler 随请求一起存进包装层，重放时无需回查 NetworkAdapter 的表
// （finish() 在回调前就删了表项，失效场景：靠回查必然查空）。
class RedirectReplayer
{
public:
    using Resender = std::function<QNetworkReply *(const HttpRequest &,
                                                   const NetworkAdapter::ReplyHandler &)>;
    using TargetAllowed = std::function<bool(const QUrl &)>;

    // log 可为空：重放被跳过/已完成属于诊断信息，走日志总线让用户能看见。
    explicit RedirectReplayer(RttTracker &rtt, core::LogBus *log = nullptr);

    void setResender(Resender resender);
    // 测试注入缝：本地 fake server 的地址不属于 12306 白名单；生产默认值仍是
    // core::isAllowedRedirectTarget（https-only + 主机白名单），不允许随意放宽。
    void setTargetAllowed(TargetAllowed predicate);

    // 包一层业务 handler：可重放的 3xx 在传输层同步重放并吞掉本次回调，
    // 最终响应才交给业务层；RTT 条目统一在业务回调之后收口。
    NetworkAdapter::ReplyHandler wrap(const HttpRequest &request,
                                      const NetworkAdapter::ReplyHandler &business) const;

private:
    // 返回真正发出的重放 reply（供调用方追踪活动 hop）；跳过时返回 nullptr。
    QNetworkReply *replay(const QUrl &url, const HttpRequest &request,
                          const NetworkAdapter::ReplyHandler &business) const;

    RttTracker &m_rtt;
    core::LogBus *m_log = nullptr;
    Resender m_resender;
    TargetAllowed m_targetAllowed = &core::isAllowedRedirectTarget;
};

} // namespace net::http

#endif // NET_REDIRECT_REPLAYER_H
