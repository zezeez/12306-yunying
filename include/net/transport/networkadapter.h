#ifndef NET_NETWORKADAPTER_H
#define NET_NETWORKADAPTER_H

#include <QByteArray>
#include <QMap>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QUrl>
#include <functional>

class QNetworkAccessManager;
class QNetworkCookieJar;
namespace core { class LogBus; }

class NetworkAdapter : public QObject
{
    Q_OBJECT
public:
    typedef std::function<void(QNetworkReply *)> ReplyHandler;

    // log 透传给内部 CookieJar：Cookie 落盘失败要走同一个日志出口。
    explicit NetworkAdapter(core::LogBus *log = nullptr);

    // anonymous=true 表示这次请求不带 Cookie（余票查询等匿名接口），
    // 但连接与 CookieJar 仍只有一套：会话状态不再按传输方法分裂。
    // 注意：setHeaders 只控制"手动拼不拼 Cookie 头"，QNAM 默认仍会从 CookieJar
    // 自动补 Cookie——真正的匿名开关在 get()/post() 里的 CookieLoadControlAttribute。
    void setHeaders(QNetworkRequest &request, const QUrl &url,
                    const QUrl &referer, bool anonymous = false) const;
    QNetworkReply *get(const QNetworkRequest &request, const ReplyHandler &handler,
                       bool anonymous = false);
    QNetworkReply *post(const QNetworkRequest &request, const QByteArray &body,
                        const ReplyHandler &handler, bool anonymous = false);
    void clearConnectionCache();
    // 关停期统一取消在途请求：abort 之后不再回调协议层，避免析构后面临悬空 this。
    void abortAllReplies();

private:
    // anonymous=true 时显式关闭 QNAM 从 CookieJar 自动补 Cookie（见 get/post）。
    QNetworkRequest applyAnonymity(const QNetworkRequest &request, bool anonymous) const;
    QNetworkReply *track(QNetworkReply *reply, const ReplyHandler &handler);
    void finish(QNetworkReply *reply);

    QNetworkAccessManager *manager;
    bool m_shuttingDown = false;
    QMap<QNetworkReply *, ReplyHandler> handlers;
};

#endif // NET_NETWORKADAPTER_H
