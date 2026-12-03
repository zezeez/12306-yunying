#ifndef NET_HTTPTRANSPORT_H
#define NET_HTTPTRANSPORT_H

#include <QMap>
#include <QUrl>
#include <QList>
#include <QVector>
#include <functional>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkReply>
#include "core/protocol/http_reply.h"
#include "core/protocol/request_params.h"
#include "net/common/protocolclient.h"
#include "net/transport/networkadapter.h"
#include "net/common/querytype.h"

class QTimer;

// 传输层：发请求、跟重定向、量 RTT。不含任何业务语义，域类通过构造注入使用它。
class HttpTransport : public net::EventClient
{
public:
    typedef std::function<void(QNetworkReply *)> ReplyHandler;
    using ReqParam = core::RequestParams;

    HttpTransport(NetMetrics &metrics, core::LogBus &log);
    ~HttpTransport();

    void setHeader(const QUrl &url, QNetworkRequest &request);
    void setHeader2(const QUrl &url, QNetworkRequest &request);
    void post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb);
    void post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers);
    void anyPost(const QUrl &url, ReqParam &param, const ReplyHandler &rcb);
    void get(const QUrl &url, const ReplyHandler &rcb);
    void get(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType);
    void get(const QUrl &url, const ReplyHandler &rcb, enum QUERYTYPE queryType);
    void get2(const QUrl &url, const ReplyHandler &rcb);
    void get2(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers);
    QNetworkReply *anyGet(const QUrl &url, const ReplyHandler &rcb);
    QNetworkReply *anyGet(const QUrl &url, const ReplyHandler &rcb,
                          QList<std::pair<QString, QString>> &headers);

    void getWithHandler(const QUrl &url, const NetworkAdapter::ReplyHandler &handler,
                        QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType,
                        int redirectCount = 0);
    // 关停：取消全部在途请求，此后 finished 不再回调协议层。
    void abortAll();
    void resetRefererUrl();
    void ignoreReply(QNetworkReply *reply);
    int caculateRTTDelay(QNetworkReply *reply, enum QNetworkReply::NetworkError errorNo);

    // 诊断/测试用：当前未收口的 RTT 计时项数。正常回包处理后应为 0——
    // 用来证明绕过 replyIsOk 的 handler（如公网 IP 回调）也不会让条目常驻。
    int pendingRttCount() const;

    // 统一的响应结论：kind 区分 Ok / 可重放重定向 / 各类失败，category 区分
    // 瞬时错误、会话失效、业务拒绝、协议错误与致命错误。调用方一律用
    // result.isOk()/isRedirect()/isRetryable() 判断，不再用 int 猜语义。
    core::ReplyResult checkResult(QNetworkReply *reply);
    // 只需要"这次响应能不能继续"时的快捷入口；语义与 checkResult 完全一致。
    core::ReplyResult checkReplyOk(QNetworkReply *reply);
    // 只在传输层 Ok 时解析 JSON 并填充 varMap；非 Ok/Redirect 不解析 body。
    core::ReplyResult replyIsOk(QNetworkReply *reply, QVariantMap &varMap);

private:
    // 重定向需要按原方法重放：把发起请求时的 method/body/头部记下来，
    // 否则 302 之后的 POST（登录、下单）会被降级成 GET 并丢掉 body。
    struct RedirectSource {
        bool isPost = false;
        QByteArray body;
        QList<std::pair<QString, QString>> headers;
        bool anonymous = false;   // 不带 Cookie 的匿名请求（含 anyGet/anyPost）
        QUERYTYPE queryType = EQUERYDEFAULT;
        int redirectCount = 0;
        // 发起请求时的业务 handler。旧实现靠 handlerFor(reply) 回查，但
        // NetworkAdapter::finish() 在回调前就删了表项，必然查空。现在随请求一起
        // 存下来，重放时无需查表即可把最终回复交回同一个业务 handler。
        NetworkAdapter::ReplyHandler handler;
    };
    // 记录发起时刻用于 RTT。重放所需的 method/body/headers/handler 全部由
    // replayAware 的 lambda 按值捕获，不需要再按 reply 存一张可查的表。
    void startRttClock(QNetworkReply *reply);
    // 同步发出重放请求；成功发出返回 true，超限/无目标返回 false。
    bool replayRedirect(const QUrl &url, const RedirectSource &source);
    // 把业务 handler 包一层：3xx 时同步重放并吞掉本次回调，最终响应才交给业务层。
    NetworkAdapter::ReplyHandler replayAware(const NetworkAdapter::ReplyHandler &business,
                                             const RedirectSource &source);

    NetworkAdapter networkAdapter;
    // 只按 reply 记发起时刻；回包一落地（含绕过 checkResult 的 handler）就由
    // replayAware 统一摘掉，条目不会常驻。
    QMap<QNetworkReply *, qint64> rttMap;
    QVector<int> rttSamples;
    // Referer 的页面基准：初始是登录页，订单/候补终态由 resetRefererUrl() 显式
    // 推进到首页。请求只读它写 Referer 头，绝不反过来改写它——避免并发请求/重放
    // 互相污染成"上一个 API 地址"。
    QUrl refererUrl;
    QTimer *rttDelayTimer = nullptr;
};

// 兼容别名：协议层各实现直接用 ReqParam 构造表单参数，避免每处都写 HttpTransport::ReqParam。
using ReqParam = HttpTransport::ReqParam;

#endif // NET_HTTPTRANSPORT_H
