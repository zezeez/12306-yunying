#ifndef NET_HTTPTRANSPORT_H
#define NET_HTTPTRANSPORT_H

#include <functional>
#include <memory>

#include <QObject>
#include <QPointer>
#include <QUrl>

#include "core/flow/request_token.h"
#include "net/common/protocolclient.h"
#include "net/transport/http_request.h"
#include "net/transport/limitedfilewriter.h"
#include "net/transport/networkadapter.h"
#include "net/transport/referer_policy.h"
#include "net/transport/reply_classifier.h"
#include "net/transport/redirect_replayer.h"
#include "net/transport/rtt_tracker.h"

namespace net::cdn { class Runtime; }

// 传输层：发请求、跟重定向、量 RTT。不含任何业务语义。
//
// 以前这里有 9 个请求入口（post×2 / get×3 / get2×2 / anyGet×2 / anyPost），
// 重定向捕获、Referer 规则、RTT 样本和 ReplyResult 判定全挤在一起。现在只有
// send(const HttpRequest&, Handler) 一个入口；请求形态由 HttpRequest 值描述，
// 四项横切关注点分别交给 RedirectReplayer / RefererPolicy / RttTracker /
// ReplyClassifier，由 send 组合。
class HttpTransport : public net::EventClient
{
public:
    using ReplyHandler = std::function<void(QNetworkReply *)>;
    using ReqParam = core::RequestParams;
    using RedirectTargetAllowed = net::http::RedirectReplayer::TargetAllowed;

    HttpTransport(NetMetrics &metrics, core::LogBus &log,
                  net::cdn::Runtime *cdnRuntime = nullptr);
    ~HttpTransport() override;

    HttpTransport(const HttpTransport &) = delete;
    HttpTransport &operator=(const HttpTransport &) = delete;

    // 唯一请求入口。返回发起的 reply（匿名探测需要它做取消/下载）。
    QNetworkReply *send(const net::http::HttpRequest &request, const ReplyHandler &handler);

    // 关停：取消全部在途请求，此后 finished 不再回调协议层。
    void abortAll();
    // 手动清连接缓存：会销毁 QNAM 内部网络线程并中断在途请求，CDN 切换路径
    // 禁止调用（L-24：旧注释暗示可以在这里清缓存，已按实际契约更正）。
    void clearConnectionCache();
    // 网络线程入口：预热 URL 所在主机的连接缓存，不发送请求。
    void preconnect(const QUrl &url);
    void resetRefererUrl();
    void ignoreReply(QNetworkReply *reply);

    // 匿名会话 JSESSIONID 快照：登录入口在匿名阶段捕获，登录态失效时清空。
    // Session 作用域用它替代 Jar 里登录态的 JSESSIONID（见 CookieAPI）。
    bool captureAnonymousSession();
    QByteArray anonymousSessionId() const;
    void clearAnonymousSession();

    // R1-B5.3：组合根在「anonymous_query 已开启」时显式调用的匿名引导。
    // 方法内再次复核开关与快照，single-flight；不循环重试，每个启动/开关周期
    // 最多发一次。引导在途时 Session 仍无快照，继续失败关闭。
    // 引导只从 LEFTTICKETINIT 的原始 Set-Cookie 读 JSESSIONID 写内存快照，
    // 不调用 captureAnonymousSession()、不读写共享 Jar。
    void establishAnonymousSession(bool anonymousQuery);
    bool anonymousBootstrapInFlight() const { return m_bootstrap.claimed(); }

    // 仅供本地 fake server 测试注入引导目标；生产保持默认 LEFTTICKETINIT。
    // 默认空 QUrl 表示走真实的 LEFTTICKETINIT。
    void setBootstrapUrl(const QUrl &url) { m_bootstrapUrl = url; }

    // 诊断/测试用：当前未收口的 RTT 计时项数。正常回包处理后应为 0。
    int pendingRttCount() const;

    // 仅供本地 fake server 测试注入目标判定；生产路径保持默认白名单不变。
    void setRedirectTargetAllowed(RedirectTargetAllowed predicate);
    // 仅供本地 fake server 测试放宽 Session Cookie 主机白名单（F26）；
    // 生产默认只允许 12306 主机，避免跨主机带走匿名 JSESSIONID。
    void setSessionCookieHostAllowed(NetworkAdapter::SessionCookieHostAllowed predicate)
    {
        networkAdapter.setSessionCookieHostAllowed(std::move(predicate));
    }

    // 统一的响应结论。调用方一律用 result.isOk()/isRedirect()/isRetryable()
    // 判断，不再用 int 猜语义。
    core::ReplyResult checkResult(QNetworkReply *reply);
    core::ReplyResult checkReplyOk(QNetworkReply *reply);
    core::ReplyResult replyIsOk(QNetworkReply *reply, QVariantMap &varMap);
    // 余票查询专用：与 replyIsOk 共用分类逻辑，但成功路径交出 QJsonDocument，
    // 避免对大体积 data 节点做 toVariant() 全树转换。
    core::ReplyResult replyIsOkDocument(QNetworkReply *reply, QJsonDocument &doc,
                                        QVariantMap &varMap);

private:
    // A4：send 是所有请求进入 QNAM 的唯一咽喉，线程闸口放在这里覆盖最全。
    // HttpTransport 本身不是 QObject，用构造期锚点对象表示网络线程归属。
    bool requireNetworkThread(const char *entry) const;
    QObject m_threadAnchor;

    // 给 reply 挂上流式落盘：数据直接写进文件，不进内存。
    // 挂在传输层而不是业务层，是为了让重定向重放出来的那个 reply 也一样落盘。
    void attachFileWriter(QNetworkReply *reply, const net::http::HttpRequest &request,
                          const std::shared_ptr<QPointer<net::LimitedFileWriter>> &writerSlot);
    // P3-5：在业务 handler 之前关文件。Qt 内部先发 QNAM::finished 再发
    // reply::finished，挂后者会让业务先看到仍打开的文件；Windows 上此时
    // QFile::remove 失败，留下半截包。
    static NetworkAdapter::ReplyHandler withFileFinalizer(
        const NetworkAdapter::ReplyHandler &handler,
        std::shared_ptr<QPointer<net::LimitedFileWriter>> writer);

    NetworkAdapter networkAdapter;
    core::flow::SingleFlight m_bootstrap;
    QUrl m_bootstrapUrl;  // 空 = 生产默认 LEFTTICKETINIT；测试可指向本地 server
    net::http::RefererPolicy m_referer;
    net::http::RttTracker m_rtt;
    net::http::RedirectReplayer m_redirect;
    net::http::ReplyClassifier m_classifier;
};

// 兼容别名：协议层各实现直接用 ReqParam 构造表单参数。
using ReqParam = HttpTransport::ReqParam;

#endif // NET_HTTPTRANSPORT_H
