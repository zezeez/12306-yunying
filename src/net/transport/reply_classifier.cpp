#include "net/transport/reply_classifier.h"
#include "core/domain/literals.h"
#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>

namespace net::http {

ReplyClassifier::ReplyClassifier(NetMetrics &metrics, core::LogBus &log, RttTracker &rtt)
    : m_metrics(metrics)
    , m_log(log)
    , m_rtt(rtt)
{
}

core::ReplyResult ReplyClassifier::classify(QNetworkReply *reply)
{
    const QNetworkReply::NetworkError errorNo = reply->error();
    // URL 的 query 可能带 token/票号，日志与结果 detail 都只记 host+path。
    const QString url = reply->request().url().toString(QUrl::RemoveQuery | QUrl::RemoveUserInfo);
    const int statusCodeInt = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    // Qt 6 把 HTTP 4xx/5xx 映射成 QNetworkReply 的 content/server 错误码；
    // 这类回包仍应按 HTTP 状态码分类，不能当传输错误丢掉 httpStatus。
    const bool httpStatusError =
        statusCodeInt >= 400 && errorNo >= QNetworkReply::ContentAccessDenied &&
        errorNo <= QNetworkReply::UnknownServerError;

    if (errorNo != QNetworkReply::NoError && !httpStatusError) {
        const QString detail = QStringLiteral("%1: 请求响应异常，错误号：%2，错误详情：%3")
                                   .arg(url).arg(errorNo).arg(reply->errorString());
        m_log.post(detail);
        if (core::isRetryableTransportError(int(errorNo))) {
            m_log.post(_("网络异常，请检查网络连接！"));
            m_metrics.inc(ENETERR);
        }
        m_rtt.finish(reply, errorNo);
        qDebug() << detail;
        core::ReplyResult result = core::makeReplyResult(
            core::ReplyKind::TransportError, int(errorNo), 0, detail);
        m_log.post(_("响应分类：%1 / %2")
                       .arg(core::replyKindName(result.kind),
                            core::failureCategoryName(result.category)));
        return result;
    }
    m_rtt.finish(reply, errorNo);

    if (core::isRedirectStatus(statusCodeInt)) {
        // 这里只做分类：真正的重放由 RedirectReplayer 执行（它拿得到发起时
        // 的业务 handler）。超限/无目标才是真失败。
        const QString target =
            reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toString();
        const int redirectCount = reply->request().attribute(kRedirectCountAttr).toInt();
        const QUrl targetUrl = core::resolveRedirectUrl(reply->request().url(), target);
        if (redirectCount >= kMaxRedirects || targetUrl.isEmpty()) {
            const QString detail =
                _("重定向次数过多或缺少跳转地址，已放弃请求：%1").arg(url);
            m_log.post(detail);
            qWarning() << "redirect abandoned" << core::replyKindName(core::ReplyKind::RedirectLimit)
                       << target;
            m_metrics.inc(EBADREPLY);
            return core::makeReplyResult(core::ReplyKind::RedirectLimit, 0,
                                         statusCodeInt, detail);
        }
        // Redirect 不是失败：最终响应会再次进入同一个 handler。
        return core::makeReplyResult(core::ReplyKind::Redirect, 0, statusCodeInt);
    }
    if (statusCodeInt != 200) {
        const QString detail = QStringLiteral("请求(%1)服务器HTTP状态码返回错误(%2)")
                                   .arg(url).arg(statusCodeInt);
        m_log.post(detail);
        qDebug() << detail;
        m_metrics.inc(EBADREPLY);
        core::ReplyResult result = core::makeReplyResult(
            core::ReplyKind::HttpStatusError, 0, statusCodeInt, detail);
        m_log.post(_("响应分类：%1 / %2")
                       .arg(core::replyKindName(result.kind),
                            core::failureCategoryName(result.category)));
        return result;
    }

    return core::makeReplyResult(core::ReplyKind::Ok, 0, statusCodeInt);
}

core::ReplyResult ReplyClassifier::parseJson(QNetworkReply *reply, QVariantMap &varMap)
{
    const core::ReplyResult check = classify(reply);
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
        m_log.post(detail);
        m_metrics.inc(EBADREPLY);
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
        m_log.post(detail);
        // 响应体里可能带 passenger_id_no 这类证件号，只记长度，不落原文。
        qDebug() << QStringLiteral("JSON 解析失败的响应体 %1 字节，已省略")
                        .arg(content.size());
        m_metrics.inc(EBADREPLY);
        return core::makeReplyResult(core::ReplyKind::MalformedJson, 0,
                                     check.httpStatus, detail);
    }

    varMap = jsonDoc.toVariant().toMap();
    return check;
}

} // namespace net::http
