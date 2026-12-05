#ifndef NET_REFERER_POLICY_H
#define NET_REFERER_POLICY_H

#include <QUrl>

#include "net/transport/http_request.h"

class QNetworkRequest;
class NetworkAdapter;

namespace net::http {

// Referer 的页面基准。它只被读取，绝不随每次请求改写——避免并发请求/重放
// 把基准污染成"上一个 API 地址"。订单/候补终态通过 reset() 显式推进到首页。
class RefererPolicy
{
public:
    explicit RefererPolicy(const QUrl &loginPage);

    void reset();
    void apply(NetworkAdapter &adapter, QNetworkRequest &request,
               const QUrl &url, CookieScope cookies) const;

private:
    QUrl m_page;
};

} // namespace net::http

#endif // NET_REFERER_POLICY_H
