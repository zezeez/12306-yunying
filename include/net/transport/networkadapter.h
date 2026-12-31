#ifndef NET_NETWORKADAPTER_H
#define NET_NETWORKADAPTER_H

#include <QByteArray>
#include <QMap>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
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
    // F26：Session 作用域的 JSESSIONID 只允许发往 12306 主机。测试可注入
    // 本地 fake server 的 host；生产保持默认白名单，不因重定向把会话带到别处。
    using SessionCookieHostAllowed = std::function<bool(const QString &)>;
    void setSessionCookieHostAllowed(SessionCookieHostAllowed predicate);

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
    // 预热 QNAM 到目标主机的连接（按 URL scheme 选择 TLS/明文，走已安装的
    // ProxyFactory），不会发起业务请求。仅网络线程调用。
    void preconnect(const QUrl &url);
    // 匿名会话 JSESSIONID 快照（转发给内部 CookieAPI）。匿名阶段捕获/显式引导
    // 建立，登录态失效时清空；Session 作用域只用这个快照。快照为空时失败关闭，
    // 不回退 Jar 里的登录 JSESSIONID（R1-B5.3）。
    // establishAnonymousSession() 属于组合根/传输层，不在这里自行发起：
    // 传输层不能替调用方判断配置开关，也不能在 Session 路径上发引导请求。
    bool captureAnonymousSession();
    QByteArray anonymousSessionId() const;
    // 只由匿名引导/回包刷新路径调用：写入内存快照，不进 Jar、不落盘。
    void setAnonymousSessionId(const QByteArray &id);
    void clearAnonymousSession();
    // 关停专用，一次性且不可恢复：取消全部在途请求；调用之后本实例永久拒绝
    // 新请求（send/preconnect 直接丢弃、finished 不再回调协议层），避免析构后
    // 面临悬空 this。这不是可复用的"切网/登出"接口——需要继续发请求请重建实例。
    void shutdownAndAbortAll();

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
    // 诊断出口：Session 无快照时只记一次"未捕获"，区别于引导失败/网络错误。
    core::LogBus *m_log = nullptr;
    // 逻辑 const：去重标记只影响诊断日志，不改变请求语义。
    mutable bool m_loggedMissingSnapshot = false;
    mutable bool m_loggedDisallowedSessionHost = false;
    SessionCookieHostAllowed m_sessionCookieHostAllowed;
    bool m_shuttingDown = false;
    QMap<QNetworkReply *, ReplyHandler> handlers;
    QMap<QNetworkReply *, net::http::CookieScope> replyScopes;
};

#endif // NET_NETWORKADAPTER_H
