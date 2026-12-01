#include "net/httptransport.h"
#include "net/nethelper.h"
#include "core/domain/literals.h"
#include "12306.h"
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

HttpTransport::HttpTransport(NetHelper &owner) : owner(owner)
{
    refererUrl.setUrl(_("https://kyfw.12306.cn/otn/resources/login.html"));
    rttDelayTimer = new QTimer;
    QObject::connect(rttDelayTimer, &QTimer::timeout, &owner, [this, &owner]() {
        if (rttSamples.isEmpty()) {
            return;
        }
        int total = 0;
        for (auto &d : rttSamples) {
            total += d;
        }
        total /= rttSamples.size();
        owner.events()->delayUpdated(total);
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
    networkAdapter.setHeaders(request, url, refererUrl);
    refererUrl = url;
}

void HttpTransport::setHeader2(const QUrl &url, QNetworkRequest &request)
{
    networkAdapter.setHeaders(request, url, refererUrl, true);
    refererUrl = url;
}

void HttpTransport::post(const QUrl &url, ReqParam &param, const ReplyHandler &rcb, QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    this->setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toUtf8(), it->second.toUtf8());
    }
    param.finish();
    const QByteArray body = param.get().toUtf8();
    QNetworkReply *reply = networkAdapter.post(
        request, body,
        rcb);
    RedirectSource source;
    source.isPost = true;
    source.body = body;
    source.headers = headers;
    rememberRequest(reply, source);
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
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
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    param.finish();
    const QByteArray body = param.get().toUtf8();
    QNetworkReply *reply = networkAdapter.post(
        request, body,
        rcb);
    RedirectSource source;
    source.isPost = true;
    source.body = body;
    source.anonymous = true;
    rememberRequest(reply, source);
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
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
    request.setAttribute(QNetworkRequest::User, queryType);
    request.setAttribute(kRedirectCountAttr, redirectCount);
    this->setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    QNetworkReply *reply = networkAdapter.get(request, handler);
    RedirectSource source;
    source.headers = headers;
    source.queryType = queryType;
    source.redirectCount = redirectCount;
    rememberRequest(reply, source);
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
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
    this->setHeader2(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    QNetworkReply *reply = networkAdapter.get(
        request, rcb,
        true);
    RedirectSource source;
    source.headers = headers;
    source.anonymous = true;
    rememberRequest(reply, source);
    QDateTime time = QDateTime::currentDateTime();
    rttMap.insert(reply, time.toMSecsSinceEpoch());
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
    request.setRawHeader("upgrade-insecure-", "1");
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    request.setRawHeader("User-Agent", USERAGENT);
    QNetworkReply *reply = networkAdapter.get(
        request, rcb,
        true);
    RedirectSource source;
    source.anonymous = true;
    rememberRequest(reply, source);
    return reply;
}

QNetworkReply *HttpTransport::anyGet(const QUrl &url, const ReplyHandler &rcb,
                                 QList<std::pair<QString, QString>> &headers)
{
    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
    request.setHeader(QNetworkRequest::ContentTypeHeader, _("application/x-www-form-urlencoded; charset=UTF-8"));
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    request.setRawHeader("User-Agent", USERAGENT);
    QNetworkReply *reply = networkAdapter.get(
        request, rcb,
        true);
    RedirectSource source;
    source.headers = headers;
    source.anonymous = true;
    rememberRequest(reply, source);
    return reply;
}

void HttpTransport::rememberRequest(QNetworkReply *reply, const RedirectSource &source)
{
    if (!reply) {
        return;
    }
    // 少数 handler 不会走到 checkReplyOk，表项可能残留；超过上限时整体清理一次。
    if (redirectSources.size() > 1024) {
        redirectSources.clear();
    }
    redirectSources.insert(reply, source);
}

void HttpTransport::replayRedirect(QNetworkReply *reply, const QUrl &url,
                                   const RedirectSource &source)
{
    redirectSources.remove(reply);
    const NetworkAdapter::ReplyHandler handler = networkAdapter.handlerFor(reply);
    if (!handler) {
        return;
    }

    QNetworkRequest request;
    request.setUrl(url);
    request.setTransferTimeout(REQUESTTIMEOUT);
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

    QNetworkReply *next = nullptr;
    if (source.isPost) {
        next = networkAdapter.post(request, source.body, handler);
    } else {
        next = networkAdapter.get(request, handler, source.anonymous);
    }

    RedirectSource nextSource = source;
    nextSource.redirectCount = source.redirectCount + 1;
    rememberRequest(next, nextSource);
    rttMap.insert(next, QDateTime::currentDateTime().toMSecsSinceEpoch());
}

void HttpTransport::abortAll()
{
    if (rttDelayTimer) {
        rttDelayTimer->stop();
    }
    networkAdapter.abortAllReplies();
    rttMap.clear();
    redirectSources.clear();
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
        owner.events()->networkQualityUpdated(-1);
        //rttSamples.clear();
        return -1;
    }
    if (sample) {
        QDateTime time = QDateTime::currentDateTime();
        int rttDelay = time.toMSecsSinceEpoch() - sample;
        rttSamples.append(rttDelay);
        owner.events()->networkQualityUpdated(rttDelay);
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
        owner.events()->networkQualityUpdated(rttDelay);
        rttSamples.clear();
    }*/
    //owner.events()->networkQualityUpdated(rttDelay);
    return 0;
}

int HttpTransport::checkReplyOk(QNetworkReply *reply)
{
    enum QNetworkReply::NetworkError errorNo = reply->error();

    if (errorNo != QNetworkReply::NoError) {
        owner.logMessage(QStringLiteral("%1: 请求响应异常，错误号：%2，错误详情：%3")
                            .arg(reply->request().url().url()).arg(errorNo).arg(reply->errorString()));
        if (errorNo == QNetworkReply::HostNotFoundError ||
            errorNo == QNetworkReply::TimeoutError ||
            errorNo == QNetworkReply::UnknownNetworkError) {
            owner.logMessage(_("网络异常，请检查网络连接！"));
            owner.netStatInc(ENETERR);
        }
        caculateRTTDelay(reply, errorNo);
        qDebug() << QStringLiteral("%1: 请求响应异常，错误号：%2，错误详情：%3")
                            .arg(reply->request().url().url()).arg(errorNo).arg(reply->errorString());
        return -1;
    }
    caculateRTTDelay(reply, errorNo);

    QVariant statusCode =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);

    int statusCodeInt = statusCode.toInt();
    if (statusCodeInt == 301 || statusCodeInt == 302)
    {
        // The target URL if it was a redirect:
        QString redirectionTargetUrl =
            reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toString();
        const int redirectCount = reply->request().attribute(kRedirectCountAttr).toInt();
        if (redirectCount >= kMaxRedirects) {
            owner.logMessage(_("重定向次数过多，已放弃请求：%1").arg(reply->request().url().url()));
            owner.netStatInc(EBADREPLY);
            return -1;
        }
        QUrl url(redirectionTargetUrl);
        if (url.isRelative()) {
            url = reply->request().url().resolved(url);
        }
        // 用发起时的原始方法重放：POST 的 body 必须原样带走，
        // 头部沿用原请求（Cookie 由 setHeader 重新取当前会话），
        // 否则 302 之后订单/登录请求会被降级成 GET。
        const RedirectSource source = redirectSources.value(reply);
        replayRedirect(reply, url, source);
        qDebug() << "redirect to " << redirectionTargetUrl
                 << (source.isPost ? "(POST preserved)" : "(GET)");
        // 重放已在途：本响应到此为止，绝不能把 3xx 的 body 当业务 JSON 再解析一次。
        // 这是“传输层已接管”而非“业务失败”，调用方会再收到一次最终响应。
        return -1;
    } else if (statusCodeInt != 200) {
        owner.logMessage(QStringLiteral("请求(%1)服务器HTTP状态码返回错误(%2)").arg(reply->request().url().url()).arg(statusCodeInt));
        qDebug() << QStringLiteral("请求(%1)服务器HTTP状态码返回错误(%2)").arg(reply->request().url().url()).arg(statusCodeInt);
        owner.netStatInc(EBADREPLY);
        return -1;
    }

    return 0;
}

int HttpTransport::replyIsOk(QNetworkReply *reply, QVariantMap &varMap)
{
    if (checkReplyOk(reply) < 0)
        return -1;

    QJsonParseError error;
    QByteArray content = reply->readAll();
    QJsonDocument jsonDoc;

    QByteArray contentType = reply->rawHeader(_("Content-Type").toLatin1());

    if (contentType.startsWith("application/json")) {
        jsonDoc = QJsonDocument::fromJson(content, &error);
        if (error.error != QJsonParseError::NoError || jsonDoc.isNull()) {
            owner.logMessage(QStringLiteral("服务器返回数据JSON解析错误，错误位置：%1，错误码：%2，错误描述：%3")
                                .arg(error.offset).arg(error.error).arg(error.errorString()));
            // 响应体里可能带 passenger_id_no 这类证件号，只记长度，不落原文。
            qDebug() << QStringLiteral("JSON 解析失败的响应体 %1 字节，已省略")
                            .arg(content.size());
            owner.netStatInc(EBADREPLY);
            return -1;
        }
    } else {
        //owner.logMessage(QStringLiteral("服务器返回错误"));
        varMap.insert(_("data"), content);
        varMap.insert(_("Content-Type"), contentType);
        QString s = QString::fromUtf8(content);
        if (s.contains(_("网络可能存在问题，请您重试一下"))) {
            owner.logMessage(_("%1: 12306响应异常，可能此设备已暂时被限制访问").arg(reply->request().url().url()));
            qDebug() << _("%1: 12306响应异常，可能此设备已暂时被限制访问").arg(reply->request().url().url());
        }
        owner.netStatInc(EBADREPLY);
        return -1;
    }

    varMap = jsonDoc.toVariant().toMap();
    return 0;
}

// Only care about Set-Cookie header
void HttpTransport::ignoreReply(QNetworkReply *reply)
{
    checkReplyOk(reply);
}
