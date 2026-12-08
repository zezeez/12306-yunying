#ifndef NET_NETWORKADAPTER_H
#define NET_NETWORKADAPTER_H

#include <QByteArray>
#include <QMap>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QUrl>
#include <functional>

#include "net/transport/http_request.h"

class QNetworkAccessManager;
class QNetworkCookieJar;
namespace core { class LogBus; }
namespace net::cdn { class Runtime; }

class NetworkAdapter : public QObject
{
    Q_OBJECT
public:
    typedef std::function<void(QNetworkReply *)> ReplyHandler;

    // log 透传给内部 CookieJar：Cookie 落盘失败要走同一个日志出口。
    // cdnRuntime 非空时给 QNAM 安装专用代理工厂；空指针保持原有直连行为。
    explicit NetworkAdapter(core::LogBus *log = nullptr,
                            net::cdn::Runtime *cdnRuntime = nullptr);

    // Cookie 作用域按请求指定，连接与 CookieJar 仍只有一套：会话状态不再按
    // 传输方法分裂。setHeaders 根据 scope 决定手动拼哪些 Cookie（Session 只拼
    // JSESSIONID、None 不拼），QNAM 的自动补 Cookie 由 applyCookieScope 关掉。
    void setHeaders(QNetworkRequest &request, const QUrl &url,
                    const QUrl &referer,
                    net::http::CookieScope cookies = net::http::CookieScope::Full) const;
    QNetworkReply *get(const QNetworkRequest &request, const ReplyHandler &handler,
                       net::http::CookieScope cookies = net::http::CookieScope::Full);
    QNetworkReply *post(const QNetworkRequest &request, const QByteArray &body,
                        const ReplyHandler &handler,
                        net::http::CookieScope cookies = net::http::CookieScope::Full);
    void clearConnectionCache();
    // 匿名会话 JSESSIONID 快照（转发给内部 CookieAPI）。登录动作开始前捕获，
    // 登录态失效时清空；Session 作用域用快照覆盖 Jar 里登录态的 JSESSIONID。
    bool captureAnonymousSession();
    QByteArray anonymousSessionId() const;
    void clearAnonymousSession();
    // 关停期统一取消在途请求：abort 之后不再回调协议层，避免析构后面临悬空 this。
    void abortAllReplies();

private:
    // Session/None 时显式关闭 QNAM 从 CookieJar 自动补 Cookie、以及把回包
    // Set-Cookie 写回 Jar（见 get/post）。两个方向都要封死，才能真正隔离。
    QNetworkRequest applyCookieScope(const QNetworkRequest &request,
                                     net::http::CookieScope cookies) const;
    QNetworkReply *track(QNetworkReply *reply, const ReplyHandler &handler,
                         net::http::CookieScope cookies);
    void finish(QNetworkReply *reply);
    // Session 回包若换发 JSESSIONID，用它刷新匿名快照；不经过 CookieJar，
    // 因此不会污染登录态的 JSESSIONID（见 finish）。
    void refreshAnonymousSession(QNetworkReply *reply) const;

    QNetworkAccessManager *manager;
    bool m_shuttingDown = false;
    QMap<QNetworkReply *, ReplyHandler> handlers;
    QMap<QNetworkReply *, net::http::CookieScope> replyScopes;
};

#endif // NET_NETWORKADAPTER_H
