#include "net/transport/referer_policy.h"
#include "net/transport/networkadapter.h"
#include "net/common/endpoints.h"
#include "core/domain/literals.h"

namespace net::http {

RefererPolicy::RefererPolicy(const QUrl &loginPage)
    : m_page(loginPage)
{
}

void RefererPolicy::reset()
{
    m_page.setUrl(_("https://kyfw.12306.cn/otn/view/index.html"));
}

void RefererPolicy::apply(NetworkAdapter &adapter, QNetworkRequest &request,
                          const QUrl &url, CookieScope cookies) const
{
    adapter.setHeaders(request, url, m_page, cookies);
}

} // namespace net::http
