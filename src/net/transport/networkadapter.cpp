#include "net/transport/networkadapter.h"

#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QSslConfiguration>
#include <QStringList>

#include "net/cdn/cdnproxy.h"
#include "net/transport/cookieapi.h"
#include "net/transport/http_request.h"
#include "net/common/endpoints.h"
#include "net/common/useragent.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

#include <utility>

NetworkAdapter::NetworkAdapter(core::LogBus *log, net::cdn::Runtime *cdnRuntime)
    : manager(new QNetworkAccessManager(this))
    , m_log(log)
{
    // QNAM 接管 factory 所有权；禁用时 factory 返回 NoProxy，无需改业务请求。
    if (cdnRuntime != nullptr) {
        manager->setProxyFactory(new net::cdn::ProxyFactory(cdnRuntime));
    }
    // 只保留一套连接与 CookieJar：之前按 get2/anyGet 走次 Jar 的写法会让
    // 查询与下单落在两个会话里，重启后次 Jar 丢失，登录态难以解释。
    manager->setCookieJar(new CookieAPI(log));
    connect(manager, &QNetworkAccessManager::finished,
            this, &NetworkAdapter::finish);
}

namespace {

// 容器会话 Cookie 白名单：Session 作用域只放行这些，登录态（tk/uamtk/设备指纹）
// 一律不过滤出来。12306 的 queryE→queryG 链只要求 JSESSIONID 这类容器会话标识。
bool isSessionCookie(const QNetworkCookie &cookie)
{
    return cookie.name().compare("JSESSIONID", Qt::CaseInsensitive) == 0;
}

// F26：与重定向白名单同源的精确主机表。不使用后缀匹配，
// 避免 evil-12306.cn 之类的域名拿到匿名 JSESSIONID。
bool defaultSessionCookieHostAllowed(const QString &host)
{
    static const QStringList allowed{
        QStringLiteral("kyfw.12306.cn"),
        QStringLiteral("epay.12306.cn"),
        QStringLiteral("www.12306.cn"),
        QStringLiteral("12306.cn"),
    };
    return allowed.contains(host, Qt::CaseInsensitive);
}

} // namespace

void NetworkAdapter::setSessionCookieHostAllowed(SessionCookieHostAllowed predicate)
{
    m_sessionCookieHostAllowed = std::move(predicate);
}

void NetworkAdapter::setHeaders(QNetworkRequest &request, const QUrl &url,
                                const QUrl &referer,
                                net::http::CookieScope cookies) const
{
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    request.setRawHeader("Origin", (referer.scheme() + QStringLiteral("://") +
                                    referer.host()).toLatin1());
    request.setRawHeader("Referer", referer.url().toLatin1());

    if (cookies == net::http::CookieScope::None) {
        return;
    }
    const QNetworkCookieJar *cookieJar = manager->cookieJar();
    const QList<QNetworkCookie> cookieList = cookieJar->cookiesForUrl(url);

    if (cookies == net::http::CookieScope::Session) {
        // R1-B5.3：Session 只认匿名快照。快照为空时失败关闭——不拼 Cookie 头，
        // 更不从 cookieList 回退到 Jar 里的登录 JSESSIONID。记住登录重启后
        // captureAnonymousSession() 必然拒绝，旧回退会让第一发查询落在登录会话上。
        // 这里只记一次诊断，引导失败/网络错误由 HttpTransport 分别记录。
        const QByteArray sessionId = anonymousSessionId();
        if (sessionId.isEmpty()) {
            if (m_log != nullptr && !m_loggedMissingSnapshot) {
                m_log->post(_("匿名会话未捕获：Session 查询已失败关闭，不复用登录 JSESSIONID"));
                m_loggedMissingSnapshot = true;
            }
            return;
        }
        // F26：即使快照存在，也只能发给 12306 主机；跨主机请求宁可不带 Cookie。
        const SessionCookieHostAllowed &allowed = m_sessionCookieHostAllowed
            ? m_sessionCookieHostAllowed
            : SessionCookieHostAllowed(defaultSessionCookieHostAllowed);
        if (!allowed(url.host())) {
            if (m_log != nullptr && !m_loggedDisallowedSessionHost) {
                m_log->post(_("Session Cookie 目标主机不在白名单，已拒绝携带 JSESSIONID"));
                m_loggedDisallowedSessionHost = true;
            }
            return;
        }
        request.setRawHeader("Cookie", "JSESSIONID=" + sessionId);
        return;
    }

    QByteArray cookieHeader;
    for (const QNetworkCookie &cookie : cookieList) {
        cookieHeader.append(cookie.toRawForm(QNetworkCookie::NameAndValueOnly));
        cookieHeader.append("; ");
    }
    if (cookieHeader.size() > 2) {
        cookieHeader.chop(2);
        request.setRawHeader("Cookie", cookieHeader);
    }
}

QNetworkRequest NetworkAdapter::applyCookieScope(const QNetworkRequest &request,
                                                 net::http::CookieScope cookies) const
{
    if (cookies == net::http::CookieScope::Full) {
        return request;
    }
    // Cookie 隔离必须双向封死，单向只挡住"出"仍会被回包污染：
    //   CookieLoadControlAttribute=Automatic 让 QNAM 从共享 Jar 补 Cookie，
    //     Session 靠上面手动拼的白名单放行 JSESSIONID，None 一条都不带；
    //   CookieSaveControlAttribute=Automatic 让回包 Set-Cookie 写回共享 Jar，
    //     匿名查询换发的 JSESSIONID 会覆盖登录态值，下单就带上错误会话。
    // 两者都切 Manual 才等价旧版 nam2 独立 Jar 的隔离语义；匿名会话的新值
    // 由 finish() 从回包读出、只刷新快照，不进 Jar。
    QNetworkRequest adjusted = request;
    adjusted.setAttribute(QNetworkRequest::CookieLoadControlAttribute,
                          QNetworkRequest::Manual);
    adjusted.setAttribute(QNetworkRequest::CookieSaveControlAttribute,
                          QNetworkRequest::Manual);
    return adjusted;
}

QNetworkReply *NetworkAdapter::get(const QNetworkRequest &request,
                                   const ReplyHandler &handler,
                                   net::http::CookieScope cookies)
{
    return track(manager->get(applyCookieScope(request, cookies)), handler, cookies);
}

QNetworkReply *NetworkAdapter::post(const QNetworkRequest &request,
                                    const QByteArray &body, const ReplyHandler &handler,
                                    net::http::CookieScope cookies)
{
    return track(manager->post(applyCookieScope(request, cookies), body), handler, cookies);
}

void NetworkAdapter::preconnect(const QUrl &url)
{
    if (m_shuttingDown || !url.isValid() || url.host().isEmpty()) {
        return;
    }
    if (url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0) {
        // 与业务 HTTPS 请求保持相同的 ALPN 候选（HTTP/2 优先、回退 HTTP/1.1），
        // 让预热建立的连接缓存键与后续真实请求一致，T0 首查可直接复用。
        // QNAM 只有在 SSL 配置的 ALPN 候选包含 h2 时才为 preconnect-https 打开
        // HTTP/2（与普通 https 请求默认允许 h2 的行为一致），连接缓存键才会命中。
        QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
        ssl.setAllowedNextProtocols(QList<QByteArray>{
            QByteArray(QSslConfiguration::ALPNProtocolHTTP2),
            QByteArray(QSslConfiguration::NextProtocolHttp1_1)});
        manager->connectToHostEncrypted(url.host(), static_cast<quint16>(url.port(443)), ssl);
    } else if (url.scheme().compare(QStringLiteral("http"), Qt::CaseInsensitive) == 0) {
        manager->connectToHost(url.host(), static_cast<quint16>(url.port(80)));
    }
}

bool NetworkAdapter::captureAnonymousSession()
{
    auto *jar = qobject_cast<CookieAPI *>(manager->cookieJar());
    return jar ? jar->captureAnonymousSession() : false;
}

QByteArray NetworkAdapter::anonymousSessionId() const
{
    auto *jar = qobject_cast<const CookieAPI *>(manager->cookieJar());
    return jar ? jar->anonymousSessionId() : QByteArray();
}

void NetworkAdapter::setAnonymousSessionId(const QByteArray &id)
{
    if (auto *jar = qobject_cast<CookieAPI *>(manager->cookieJar())) {
        jar->setAnonymousSessionId(id);
    }
}

void NetworkAdapter::clearAnonymousSession()
{
    if (auto *jar = qobject_cast<CookieAPI *>(manager->cookieJar())) {
        jar->clearAnonymousSession();
        // 新一轮会话允许再报一次"未捕获"，否则用户只会在首次启动时看到诊断。
        m_loggedMissingSnapshot = false;
    }
}

QNetworkReply *NetworkAdapter::track(QNetworkReply *reply, const ReplyHandler &handler,
                                     net::http::CookieScope cookies)
{
    Q_ASSERT_X(handler, "NetworkAdapter::track", "A reply handler is required");
    handlers.insert(reply, handler);
    replyScopes.insert(reply, cookies);
    return reply;
}

void NetworkAdapter::refreshAnonymousSession(QNetworkReply *reply) const
{
    // Save=Manual 只阻止 QNAM 把 Set-Cookie 写进 Jar，响应头本身仍可读。
    // 匿名查询回包换发的 JSESSIONID 只更新内存快照，绝不回写共享 Jar——
    // 这正是旧版 cookieJar2 收下匿名会话、主 Jar 保留登录态的隔离效果。
    // 若服务端回显的是登录 JSESSIONID，或 Jar 仍有 tk/uamtk 且值没变，
    // 都不能当成"换发的新匿名会话"接受，否则会把假恢复写进快照。
    auto *jar = qobject_cast<CookieAPI *>(manager->cookieJar());
    if (jar == nullptr) {
        return;
    }
    // 绝大多数回包不带 Set-Cookie，先用 O(1) 头判断短路，避免每个回包
    // 都做两次全量 Cookie 扫描（loginSessionId / hasLoginCookies）。
    if (!reply->hasRawHeader("Set-Cookie")) {
        return;
    }
    const QByteArray loginSessionId = jar->loginSessionId();
    const bool hasLoginCookies = jar->hasLoginCookies();
    const QByteArray current = jar->anonymousSessionId();
    for (const auto &pair : reply->rawHeaderPairs()) {
        if (pair.first.compare("Set-Cookie", Qt::CaseInsensitive) != 0) {
            continue;
        }
        const QList<QNetworkCookie> parsed = QNetworkCookie::parseCookies(pair.second);
        for (const QNetworkCookie &cookie : parsed) {
            if (!isSessionCookie(cookie) || cookie.value().isEmpty()) {
                continue;
            }
            const QByteArray next = cookie.value();
            if (!loginSessionId.isEmpty() && next == loginSessionId) {
                return;  // 服务端回显登录值：不是匿名会话
            }
            if (hasLoginCookies && next == current) {
                return;  // 登录态未变、值也未变：不构造假恢复
            }
            jar->setAnonymousSessionId(next);
            return;
        }
    }
}

void NetworkAdapter::finish(QNetworkReply *reply)
{
    const ReplyHandler handler = handlers.value(reply);
    handlers.remove(reply);
    const net::http::CookieScope cookies = replyScopes.take(reply);
    if (m_shuttingDown) {
        // 关停中：只清理，不回调协议对象（它们可能已经被销毁）。
        reply->deleteLater();
        return;
    }
    // 在业务 handler 之前刷新：同一批回包里后续查询能立刻用上新快照；
    // Full 不刷新（登录换发的新值仍在 Jar 里，由 captureAnonymousSession 管理）。
    if (cookies == net::http::CookieScope::Session) {
        refreshAnonymousSession(reply);
    }
    if (handler) {
        handler(reply);
    }
    reply->deleteLater();
}

void NetworkAdapter::shutdownAndAbortAll()
{
    // 先置位：abort() 可能同步派发 finished()，finish() 靠这个标记决定只清理不回调。
    m_shuttingDown = true;
    const QList<QNetworkReply *> replies = handlers.keys();
    for (QNetworkReply *reply : replies) {
        if (!reply) {
            continue;
        }
        reply->abort();
        // abort() 同步发了 finished() 的，finish() 已摘除并 deleteLater；
        // 只有仍在表里的才需要这里补一次清理（避免同一 reply 被 deleteLater 两次）。
        if (handlers.remove(reply) > 0) {
            replyScopes.remove(reply);
            reply->deleteLater();
        }
    }
    handlers.clear();
    replyScopes.clear();
}
