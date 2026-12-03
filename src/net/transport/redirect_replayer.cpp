#include "net/transport/redirect_replayer.h"
#include "net/transport/referer_policy.h"
#include "net/transport/rtt_tracker.h"
#include "core/protocol/http_reply.h"
#include "core/domain/literals.h"
#include <QDebug>

namespace net::http {

RedirectReplayer::RedirectReplayer(RttTracker &rtt)
    : m_rtt(rtt)
{
}

void RedirectReplayer::setResender(Resender resender)
{
    m_resender = std::move(resender);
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
            if (count < kMaxRedirects && !url.isEmpty()) {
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

bool RedirectReplayer::replay(const QUrl &url, const HttpRequest &request,
                              const NetworkAdapter::ReplyHandler &business) const
{
    if (!business || url.isEmpty() || !m_resender) {
        qWarning() << "redirect replay skipped: no handler or empty target"
                   << core::replyKindName(core::ReplyKind::RedirectLimit);
        return false;
    }

    HttpRequest next = request;
    next.url = url;
    next.redirectPolicy.redirectCount = request.redirectPolicy.redirectCount + 1;
    // 与原实现一致：重放请求重新计时（匿名探测的首发不计样本，重放计）。
    next.rtt = RttMode::Sample;
    m_resender(next, business);

    // 只记 host+path：URL 的 query 可能带 token/票号，不落原文。
    qDebug() << "redirect replayed"
             << url.toString(QUrl::RemoveQuery | QUrl::RemoveUserInfo)
             << (request.method == Method::Post ? "(POST preserved)" : "(GET)");
    return true;
}

} // namespace net::http
