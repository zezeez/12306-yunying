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
#ifdef HAS_CDN
    if (url.host() == _("kyfw.12306.cn")) {
        QString mainCdn = owner.cdn.getMainCdn();
        if (!mainCdn.isEmpty()) {
            request.setIpAddress(mainCdn);
            //qDebug() << "main cdn: " << mainCdn;
        }
    }

    request.setPeerVerifyName(url.host());
#endif
    this->setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toUtf8(), it->second.toUtf8());
    }
    param.finish();
    QNetworkReply *reply = networkAdapter.post(
        request, param.get().toUtf8(),
        rcb);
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
    QNetworkReply *reply = networkAdapter.post(
        request, param.get().toUtf8(),
        rcb);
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
#ifdef HAS_CDN
    if (url.host() == _("kyfw.12306.cn")) {
        QString mainCdn = owner.cdn.getMainCdn();
        if (!mainCdn.isEmpty()) {
            request.setIpAddress(mainCdn);
        }
    }
    request.setPeerVerifyName(url.host());
    //qDebug() << request.ipAddress();
#endif
    this->setHeader(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    QNetworkReply *reply = networkAdapter.get(request, handler);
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
#ifdef HAS_CDN
    static int reqCount;
    if (reqCount++ < 16) {
        request.setIpAddress(owner.cdn.getCurCdn());
    } else {
        QString cur = owner.cdn.getCurCdn();
        QString next = owner.cdn.getNextCdn();
        if (!next.isEmpty()) {
            request.setIpAddress(next);
            if (cur != next) {
                networkAdapter.clearSecondaryConnectionCache();
            }
        }
        reqCount = 0;
    }
    request.setPeerVerifyName(url.host());
    //qDebug() << request.ipAddress();
#endif
    this->setHeader2(url, request);
    QList<std::pair<QString, QString>>::const_iterator it;
    for (it = headers.cbegin(); it != headers.cend(); ++it) {
        request.setRawHeader(it->first.toLatin1(), it->second.toLatin1());
    }
    QNetworkReply *reply = networkAdapter.get(
        request, rcb,
        true);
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
    return networkAdapter.get(
        request, rcb,
        true);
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
    return networkAdapter.get(
        request, rcb,
        true);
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
        // 重发时原请求的 Referer/Cookie 等头必须带上，否则 12306 会当作未登录请求拒绝。
        QList<std::pair<QString, QString>> headers;
        const QList<QByteArray> rawHeaders = reply->request().rawHeaderList();
        for (const QByteArray &name : rawHeaders) {
            if (name.compare("Cookie", Qt::CaseInsensitive) == 0 ||
                name.compare("Host", Qt::CaseInsensitive) == 0 ||
                name.compare("Content-Length", Qt::CaseInsensitive) == 0 ||
                name.compare("Connection", Qt::CaseInsensitive) == 0) {
                continue;
            }
            headers.append(qMakePair(QString::fromLatin1(name),
                                     QString::fromLatin1(reply->request().rawHeader(name))));
        }
        getWithHandler(url, networkAdapter.handlerFor(reply), headers, EQUERYDEFAULT, redirectCount + 1);
        qDebug() << "redirect to " << redirectionTargetUrl;
        // 重发已在途：本响应到此为止，绝不能把 3xx 的 body 当业务 JSON 再解析一次。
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
