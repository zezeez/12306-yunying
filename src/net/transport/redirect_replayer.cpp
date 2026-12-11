#include "net/transport/redirect_replayer.h"
#include "net/transport/referer_policy.h"
#include "net/transport/rtt_tracker.h"
#include "core/log/log_bus.h"
#include "core/protocol/http_reply.h"
#include "core/domain/literals.h"

namespace net::http {

RedirectReplayer::RedirectReplayer(RttTracker &rtt, core::LogBus *log)
    : m_rtt(rtt), m_log(log)
{
}

void RedirectReplayer::setResender(Resender resender)
{
    m_resender = std::move(resender);
}

void RedirectReplayer::setTargetAllowed(TargetAllowed predicate)
{
    m_targetAllowed = std::move(predicate);
}

NetworkAdapter::ReplyHandler RedirectReplayer::wrap(
    const HttpRequest &request, const NetworkAdapter::ReplyHandler &business) const
{
    return [this, request, business](QNetworkReply *reply) {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError && core::isRedirectStatus(status)) {
            const QString target =
                reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toString();
            const int count = reply->request().attribute(kRedirectCountAttr).toInt();
            const QUrl url = core::resolveRedirectUrl(reply->request().url(), target);
            // https-only + 主机白名单：跨主机/明文跳转不重放，POST body 与自定义头
            // 不会被送到白名单外的地址。该 3xx 交回业务层按 RedirectLimit 失败。
            if (count < kMaxRedirects && m_targetAllowed(url)) {
                // 3xx 本身不进 RTT 样本；最终响应会以新 reply 重新计时。
                m_rtt.forget(reply);
                replay(url, request, business);
                return;
            }
            // 超限/无目标不在这里记日志：交回业务层的 checkResult 统一报 Failed。
        }
        if (business) {
            business(reply);
        }
        // 必须放在 business 之后：classify→finish 要读计时项。
        m_rtt.forget(reply);
    };
}

QNetworkReply *RedirectReplayer::replay(const QUrl &url, const HttpRequest &request,
                                         const NetworkAdapter::ReplyHandler &business) const
{
    if (!business || url.isEmpty() || !m_resender) {
        // 重放被跳过是真实故障（请求就此丢失），必须让用户看见。
        if (m_log) {
            m_log->post(_("重定向重放已跳过：没有可用的处理器或跳转地址"));
        }
        return nullptr;
    }

    HttpRequest next = request;
    next.url = url;
    next.redirectPolicy.redirectCount = request.redirectPolicy.redirectCount + 1;
    // 与原实现一致：重放请求重新计时（匿名探测的首发不计样本，重放计）。
    next.rtt = RttMode::Sample;
    // 返回值是一等公民：重放出来的 reply 就是当前活动的 hop，调用方据此
    // 追踪/取消真正的在途请求（评审 H1）。handle 随 next 一起传下去，send()
    // 内部也会更新它，两条路径指向同一 reply。
    return m_resender(next, business);
}

} // namespace net::http
