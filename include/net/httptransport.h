#ifndef NET_HTTPTRANSPORT_H
#define NET_HTTPTRANSPORT_H

#include <QMap>
#include <QUrl>
#include <QList>
#include <QVector>
#include <functional>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkReply>
#include "core/net/request_params.h"
#include "net/protocolclient.h"
#include "net/networkadapter.h"
#include "net/querytype.h"

class QTimer;

// 一次响应检查的三态结论。用带符号整数编码，兼容历史调用点的 `if (... < 0)`：
//   Ok          ( 0) —— 正常响应，业务层可以解析 body；
//   Failed      (-1) —— 真失败（网络错误/HTTP 状态错误/解析失败/重定向超限）；
//   Redirected  (+1) —— 3xx 已由传输层同步重放接管，本次回调不算数，
//                        调用方应静默 return，最终响应会再次进入同一个 handler。
// +1 不落进 `< 0`，所以任何未显式识别它的旧调用点都不会误报 Failed；
// 新调用点用 `checkResult(reply) != ReplyCheck::Ok` 统一判断。
enum class ReplyCheck : int
{
    Failed = -1,
    Ok = 0,
    Redirected = 1,
};

// 传输层：发请求、跟重定向、量 RTT。不含任何业务语义，域类通过构造注入使用它。
class HttpTransport : public net::EventClient
{
public:
    typedef std::function<void(QNetworkReply *)> ReplyHandler;
    using ReqParam = core::RequestParams;

    HttpTransport(NetEvents &events, core::LogBus &log);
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

    // 三态响应检查。调用方统一用 checkResult()（Ok 之外一律静默结束），
    // 但保留 int 形式以兼容既有 `if (checkReplyOk(reply) < 0)` 调用点。
    ReplyCheck checkResult(QNetworkReply *reply);
    // 兼容旧调用点：只暴露 0/-1（"非零即失败"语义不因三态引入而改变）。
    // 3xx 已被 replayAware 在传输层吞掉，业务层拿不到 Redirected。
    int checkReplyOk(QNetworkReply *reply);
    // replyIsOk 只在 Ok 时填充 varMap；非 Ok（含 Redirected）返回 -1 且不解析 body。
    int replyIsOk(QNetworkReply *reply, QVariantMap &varMap);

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
