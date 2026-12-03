#include "net/transport/httptransport.h"
#include "core/protocol/http_reply.h"
#include "core/domain/literals.h"
#include "net/common/endpoints.h"
#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QTimer>

#define REQUESTTIMEOUT 10000

namespace {
// 302 重定向时把已跳转次数记在请求属性里，防止服务端互相指导致死循环
constexpr int kMaxRedirects = 5;
constexpr QNetworkRequest::Attribute kRedirectCountAttr =
    static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1);
}

HttpTransport::HttpTransport(NetMetrics &metrics, core::LogBus &log)
    : net::EventClient(metrics, log)
{
    refererUrl.setUrl(_("https://kyfw.12306.cn/otn/resources/login.html"));
    rttDelayTimer = new QTimer;
    // 定时器挂在指标对象上（它本来就是网络线程里的 QObject），不依赖组合根对象当上下文。
    QObject::connect(rttDelayTimer, &QTimer::timeout, &metrics, [this]() {
        if (rttSamples.isEmpty()) {
            return;
        }
        int total = 0;
        for (auto &d : rttSamples) {
            total += d;
        }
        total /= rttSamples.size();
        this->metrics().delayUpdated(total);
        rttSamples.clear();
    });
    rttDelayTimer->setInterval(30 * 60 * 1000);
    rttDelayTimer->start();
}

HttpTransport::~HttpTransport()
{
    delete rttDelayTimer;
}

void HttpTransport::setHeader(const QUrl &url, QNetworkRequest &request)
{
    // Referer 取"当前页面基准"，不随每次请求改写共享状态。原先这里
    // refererUrl = url 会把上一个 API 地址写进 Referer：并发请求交错时，
    // A 的基准会被 B 覆盖，重放又改一次，Referer 变成不可预测的上一个请求。
    // 12306 的 XHR Referer 本就应是页面（login/index），由 resetRefererUrl 显式推进。
    networkAdapter.setHeaders(request, url, refererUrl);
}

void HttpTransport::setHeader2(const QUrl &url, QNetworkRequest &request)
{
    networkAdapter.setHeaders(request, url, refererUrl, true);
}

void HttpTransport::post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 replayAware 按原方法重放。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    this->setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toUtf8(), it->second.toUtf8());
    }
    const QByteArray body = param.toUtf8();
    RedirectSource source;
    source.isPost = true;
    source.body = body;
    source.headers = headers;
    source.handler = rcb;
    // 用重放感知层包住业务 handler：3xx 在传输层同步重放并吞掉本次回调，
    // business 只会看到最终响应（或超限时的失败），不会重复处理。
    QNetworkReply *reply = networkAdapter.post(request, body, replayAware(rcb, source));
    startRttClock(reply);
}

void HttpTransport::post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb)
{
    QList<std::pair<QString, QString>> headers;
    post(url, param, rcb, headers);
}

void HttpTransport::anyPost(const QUrl &url, ReqParam &param, const ReplyHandler &rcb)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 replayAware 按原方法重放。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    const QByteArray body = param.toUtf8();
    RedirectSource source;
    source.isPost = true;
    source.body = body;
    source.anonymous = true;
    source.handler = rcb;
    QNetworkReply *reply = networkAdapter.post(request, body, replayAware(rcb, source), true);
    startRttClock(reply);
}

void HttpTransport::get(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers, enum QUERYTYPE queryType)
{
    getWithHandler(url,
                   rcb,
                   headers, queryType);
}

void HttpTransport::getWithHandler(const QUrl &url,
                               const NetworkAdapter::ReplyHandler &handler,
                               QList<std::pair<QString, QString>> &headers,
                               enum QUERYTYPE queryType,
                               int redirectCount)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 replayAware 按原方法重放。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::User, queryType);
    request.setAttribute(kRedirectCountAttr, redirectCount);
    this->setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    RedirectSource source;
    source.headers = headers;
    source.queryType = queryType;
    source.redirectCount = redirectCount;
    source.handler = handler;
    QNetworkReply *reply = networkAdapter.get(request, replayAware(handler, source));
    startRttClock(reply);
}

void HttpTransport::get(const QUrl &url, const ReplyHandler &rcb)
{
    QList<std::pair<QString, QString>> headers;
    get(url, rcb, headers, EQUERYDEFAULT);
}

void HttpTransport::get(const QUrl &url, const ReplyHandler &rcb, enum QUERYTYPE queryType)
{
    QList<std::pair<QString, QString>> headers;
    get(url, rcb, headers, queryType);
}

void HttpTransport::get2(const QUrl &url, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 replayAware 按原方法重放。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    this->setHeader2(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    RedirectSource source;
    source.headers = headers;
    source.anonymous = true;
    source.handler = rcb;
    QNetworkReply *reply = networkAdapter.get(request, replayAware(rcb, source), true);
    startRttClock(reply);
}

void HttpTransport::get2(const QUrl &url, const ReplyHandler &rcb)
{
    QList<std::pair<QString, QString>> headers;
    get2(url, rcb, headers);
}

QNetworkReply *HttpTransport::anyGet(const QUrl &url, const ReplyHandler &rcb)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 replayAware 按原方法重放。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("upgrade-insecure-", "1");
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    RedirectSource source;
    source.anonymous = true;
    source.handler = rcb;
    QNetworkReply *reply = networkAdapter.get(request, replayAware(rcb, source), true);
    // anyGet 是匿名查询（公网 IP 等），不进 RTT 样本；状态表条目由 replayAware 统一收口。
    return reply;
}

QNetworkReply *HttpTransport::anyGet(const QUrl &url, const ReplyHandler &rcb,
                                 QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 replayAware 按原方法重放。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    request.setRawHeader("User-Agent", USERAGENT);
    RedirectSource source;
    source.headers = headers;
    source.anonymous = true;
    source.handler = rcb;
    QNetworkReply *reply = networkAdapter.get(request, replayAware(rcb, source), true);
    return reply;
}

void HttpTransport::startRttClock(QNetworkReply *reply)
{
    if (!reply) {
        return;
    }
    rttMap.insert(reply, QDateTime::currentDateTime().toMSecsSinceEpoch());
}

NetworkAdapter::ReplyHandler HttpTransport::replayAware(
    const NetworkAdapter::ReplyHandler &business, const RedirectSource &source)
{
    return [this, business, source](QNetworkReply *reply) {
        // 只识别"可重放的 3xx"，其余一律交回业务层由其 checkResult 处理，
        // 避免重复计算 RTT 或重复打印错误日志。
        // 3xx 在传输层就地同步重放并吞掉本次回调，业务 handler 只看最终响应，
        // 既不会把 3xx 当失败，也不会重复处理。
        if (reply->error() == QNetworkReply::NoError &&
            core::isRedirectStatus(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt())) {
            const QString target =
                reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toString();
            const int count = reply->request().attribute(kRedirectCountAttr).toInt();
            const QUrl url = core::resolveRedirectUrl(reply->request().url(), target);
            if (count < kMaxRedirects && !url.isEmpty()) {
                // 3xx 本身不进 RTT 样本（最终响应会以新 reply 重新计时）。
                rttMap.remove(reply);
                replayRedirect(url, source);
                return;
            }
            // 超限/无目标不在这里记日志：交回业务层的 checkResult 统一报 Failed。
        }
        if (business) {
            business(reply);
        }
        // 统一在这里收口 RTT 计时：无论业务 handler 是否调用 replyIsOk/checkResult
        // （payclient 的公网 IP 回调等只认 error 的 handler 就不调），这份回包的
        // rttMap 条目都必须结束，否则会一直常驻到 abortAll。
        // 必须放在 business 之后：checkResult→caculateRTTDelay 要读 rttMap.value(reply)。
        rttMap.remove(reply);
    };
}

bool HttpTransport::replayRedirect(const QUrl &url, const RedirectSource &source)
{
    // 关键修复：handler 从发起时存下的 source 取，而不是回查 NetworkAdapter 的表。
    // finish() 在回调前就删了表项，handlerFor(reply) 必然为空——这就是旧实现
    // 「重放代码存在但从未发出请求」的根因。
    const NetworkAdapter::ReplyHandler business = source.handler;
    if (!business || url.isEmpty()) {
        qWarning() << "redirect replay skipped: no handler or empty target"
                   << core::replyKindName(core::ReplyKind::RedirectLimit);
        return false;
    }

    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 replayAware 按原方法重放。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::User, source.queryType);
    request.setAttribute(kRedirectCountAttr, source.redirectCount + 1);
    if (source.anonymous && source.isPost) {
        // anyPost 从来不带头部（连 Referer 都没有），重放保持一致。
        request.setHeader(QNetworkRequest::ContentTypeHeader,
                          _("application/x-www-form-urlencoded; charset=UTF-8"));
        request.setRawHeader("User-Agent", USERAGENT);
    } else if (source.anonymous) {
        setHeader2(url, request);
    } else {
        setHeader(url, request);
    }
    for (const std::pair<QString, QString> &header : source.headers) {
        request.setRawHeader(header.first.toLatin1(), header.second.toLatin1());
    }

    RedirectSource nextSource = source;
    nextSource.redirectCount = source.redirectCount + 1;
    // 重放请求同样套一层 replayAware：支持 302→302 链式跳转，且最终响应仍回原 handler。
    QNetworkReply *next = nullptr;
    if (source.isPost) {
        // 匿名 anyPost 重放也要保持匿名，否则跳转后会被 QNAM 补上 Cookie。
        next = networkAdapter.post(request, source.body, replayAware(business, nextSource),
                                   source.anonymous);
    } else {
        next = networkAdapter.get(request, replayAware(business, nextSource), source.anonymous);
    }
    startRttClock(next);
    // 只记 host+path：URL 的 query 可能带 token/票号，不落原文。
    qDebug() << "redirect replayed"
             << url.toString(QUrl::RemoveQuery | QUrl::RemoveUserInfo)
             << (source.isPost ? "(POST preserved)" : "(GET)");
    return true;
}

void HttpTransport::abortAll()
{
    if (rttDelayTimer) {
        rttDelayTimer->stop();
    }
    networkAdapter.abortAllReplies();
    rttMap.clear();
}

int HttpTransport::pendingRttCount() const
{
    return rttMap.size();
}

void HttpTransport::resetRefererUrl()
{
    refererUrl.setUrl(_("https://kyfw.12306.cn/otn/view/index.html"));
}

int HttpTransport::caculateRTTDelay(QNetworkReply *reply, enum QNetworkReply::NetworkError errorNo)
{
    qint64 sample = rttMap.value(reply);
    rttMap.remove(reply);
    if (reply->request().url().host() != _("kyfw.12306.cn")) {
        return -1;
    }
    if (errorNo != QNetworkReply::NoError) {
        metrics().networkQualityUpdated(-1);
        //rttSamples.clear();
        return -1;
    }
    if (sample) {
        QDateTime time = QDateTime::currentDateTime();
        int rttDelay = time.toMSecsSinceEpoch() - sample;
        rttSamples.append(rttDelay);
        metrics().networkQualityUpdated(rttDelay);
        return rttDelay;
    }
    /*int size = rttSamples.size();

    if (size > 3) {
        int caculSize = size;
        for (int i = 0; i < size; i++) {
            if (rttSamples[i] == -1) {
                caculSize--;
                continue;
            }
            rttDelay += rttSamples[i];
        }
        rttDelay /= caculSize;
        rttDelay >>= 1;
        metrics().networkQualityUpdated(rttDelay);
        rttSamples.clear();
    }*/
    //metrics().networkQualityUpdated(rttDelay);
    return 0;
}

core::ReplyResult HttpTransport::checkResult(QNetworkReply *reply)
{
    enum QNetworkReply::NetworkError errorNo = reply->error();
    // URL 的 query 可能带 token/票号，日志与结果 detail 都只记 host+path。
    const QString url = reply->request().url().toString(QUrl::RemoveQuery | QUrl::RemoveUserInfo);
    const int statusCodeInt =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    // Qt 6 把 HTTP 4xx/5xx 映射成 QNetworkReply 的 content/server 错误码；
    // 这类回包仍应按 HTTP 状态码分类，不能当传输错误丢掉 httpStatus。
    const bool httpStatusError =
        statusCodeInt >= 400 && errorNo >= QNetworkReply::ContentAccessDenied &&
        errorNo <= QNetworkReply::UnknownServerError;

    if (errorNo != QNetworkReply::NoError && !httpStatusError) {
        const QString detail = QStringLiteral("%1: 请求响应异常，错误号：%2，错误详情：%3")
                                   .arg(url).arg(errorNo).arg(reply->errorString());
        logMessage(detail);
        if (core::isRetryableTransportError(int(errorNo))) {
            logMessage(_("网络异常，请检查网络连接！"));
            netStatInc(ENETERR);
        }
        caculateRTTDelay(reply, errorNo);
        qDebug() << detail;
        core::ReplyResult result = core::makeReplyResult(
            core::ReplyKind::TransportError, int(errorNo), 0, detail);
        logMessage(_("响应分类：%1 / %2")
                       .arg(core::replyKindName(result.kind),
                            core::failureCategoryName(result.category)));
        return result;
    }
    caculateRTTDelay(reply, errorNo);

    if (core::isRedirectStatus(statusCodeInt)) {
        // 这里只做分类：真正的重放统一由 replayAware 执行（它能拿到发起时的业务
        // handler）。超限/无目标才是真失败，交回业务层；可跳转的返回 Redirect，
        // replayAware 会同步重放并吞掉本次回调。
        const QString target =
            reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toString();
        const int redirectCount = reply->request().attribute(kRedirectCountAttr).toInt();
        const QUrl targetUrl = core::resolveRedirectUrl(reply->request().url(), target);
        if (redirectCount >= kMaxRedirects || targetUrl.isEmpty()) {
            const QString detail =
                _("重定向次数过多或缺少跳转地址，已放弃请求：%1").arg(url);
            logMessage(detail);
            qWarning() << "redirect abandoned" << core::replyKindName(core::ReplyKind::RedirectLimit)
                       << target;
            netStatInc(EBADREPLY);
            return core::makeReplyResult(core::ReplyKind::RedirectLimit, 0,
                                         statusCodeInt, detail);
        }
        // Redirect 不是失败：最终响应会再次进入同一个 handler。
        return core::makeReplyResult(core::ReplyKind::Redirect, 0, statusCodeInt);
    }
    if (statusCodeInt != 200) {
        const QString detail = QStringLiteral("请求(%1)服务器HTTP状态码返回错误(%2)")
                                   .arg(url).arg(statusCodeInt);
        logMessage(detail);
        qDebug() << detail;
        netStatInc(EBADREPLY);
        core::ReplyResult result = core::makeReplyResult(
            core::ReplyKind::HttpStatusError, 0, statusCodeInt, detail);
        logMessage(_("响应分类：%1 / %2")
                       .arg(core::replyKindName(result.kind),
                            core::failureCategoryName(result.category)));
        return result;
    }

    return core::makeReplyResult(core::ReplyKind::Ok, 0, statusCodeInt);
}

core::ReplyResult HttpTransport::checkReplyOk(QNetworkReply *reply)
{
    return checkResult(reply);
}

core::ReplyResult HttpTransport::replyIsOk(QNetworkReply *reply, QVariantMap &varMap)
{
    // 只解析传输层 Ok 的 body；Redirect 代表"本次响应不算数"，绝不能把 3xx 的
    // HTML body 当业务 JSON 解析。
    const core::ReplyResult check = checkResult(reply);
    if (!check.isOk()) {
        return check;
    }

    QJsonParseError error;
    const QByteArray content = reply->readAll();
    const QByteArray contentType = reply->rawHeader(_("Content-Type").toLatin1());

    if (!core::isJsonContentType(contentType)) {
        // 保留 varMap 的非 JSON 载荷：checkUserReply 要靠它识别登录页 HTML。
        varMap.insert(_("data"), content);
        varMap.insert(_("Content-Type"), contentType);
        const QString url = reply->request().url().toString(QUrl::RemoveQuery | QUrl::RemoveUserInfo);
        const QString throttle = _("网络可能存在问题，请您重试一下");
        const bool limited = QString::fromUtf8(content).contains(throttle);
        const QString detail = limited
                                   ? _("%1: 12306响应异常，可能此设备已暂时被限制访问").arg(url)
                                   : QStringLiteral("非 JSON 响应：%1，Content-Type=%2")
                                         .arg(url, QString::fromUtf8(contentType));
        logMessage(detail);
        netStatInc(EBADREPLY);
        core::ReplyResult result = core::makeReplyResult(
            core::ReplyKind::NotJson, 0, check.httpStatus, detail);
        if (limited) {
            // 12306 的限流提示是瞬时状态，允许流程退避重试。
            result = result.withCategory(core::FailureCategory::Transient, detail);
        }
        return result;
    }

    const QJsonDocument jsonDoc = QJsonDocument::fromJson(content, &error);
    if (error.error != QJsonParseError::NoError || jsonDoc.isNull()) {
        const QString detail = QStringLiteral("服务器返回数据JSON解析错误，错误位置：%1，错误码：%2，错误描述：%3")
                                   .arg(error.offset).arg(error.error).arg(error.errorString());
        logMessage(detail);
        // 响应体里可能带 passenger_id_no 这类证件号，只记长度，不落原文。
        qDebug() << QStringLiteral("JSON 解析失败的响应体 %1 字节，已省略")
                        .arg(content.size());
        netStatInc(EBADREPLY);
        return core::makeReplyResult(core::ReplyKind::MalformedJson, 0,
                                     check.httpStatus, detail);
    }

    varMap = jsonDoc.toVariant().toMap();
    return check;
}

// Only care about Set-Cookie header
void HttpTransport::ignoreReply(QNetworkReply *reply)
{
    (void)checkReplyOk(reply);
}
