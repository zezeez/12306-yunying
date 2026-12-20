#include "net/transport/reply_classifier.h"
#include "core/domain/literals.h"
#include "net/transport/http_request.h"
#include <QJsonDocument>
#include <QJsonObject>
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

    // 分类规则只有一份，放在 core::classifyReply：
    // 生产路径与单元测试锁的是同一个函数，不会再分叉。
    core::ReplyFacts facts;
    facts.networkError = int(errorNo);
    facts.httpStatus = statusCodeInt;
    facts.redirectCount = reply->request().attribute(kRedirectCountAttr).toInt();
    facts.maxRedirects = kMaxRedirects;
    if (core::isRedirectStatus(statusCodeInt)) {
        const QString target =
            reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toString();
        const QUrl targetUrl = core::resolveRedirectUrl(reply->request().url(), target);
        facts.hasRedirectTarget = !targetUrl.isEmpty();
    }

    const core::ReplyKind kind = core::classifyReply(facts);

    if (kind == core::ReplyKind::TransportError) {
        const QString detail = QStringLiteral("%1: 请求响应异常，错误号：%2，错误详情：%3")
                                   .arg(url).arg(errorNo).arg(reply->errorString());
        m_log.post(detail);
        if (core::isRetryableTransportError(int(errorNo))) {
            m_log.post(_("网络异常，请检查网络连接！"));
            m_metrics.inc(ENETERR);
        }
        m_rtt.finish(reply, errorNo);
        core::ReplyResult result = core::makeReplyResult(kind, int(errorNo), 0, detail);
        m_log.post(_("响应分类：%1 / %2")
                       .arg(core::replyKindName(result.kind),
                            core::failureCategoryName(result.category)));
        return result;
    }
    m_rtt.finish(reply, errorNo);

    if (kind == core::ReplyKind::RedirectLimit) {
        // 超限或无目标才是真失败。
        const QString detail =
            _("重定向次数过多或缺少跳转地址，已放弃请求：%1").arg(url);
        m_log.post(detail);
        m_metrics.inc(EBADREPLY);
        return core::makeReplyResult(kind, 0, statusCodeInt, detail);
    }
    if (kind == core::ReplyKind::Redirect) {
        // Redirect 不是失败：最终响应会再次进入同一个 handler。
        return core::makeReplyResult(kind, 0, statusCodeInt);
    }
    if (kind == core::ReplyKind::HttpStatusError) {
        const QString detail = QStringLiteral("请求(%1)服务器HTTP状态码返回错误(%2)")
                                   .arg(url).arg(statusCodeInt);
        m_log.post(detail);
        m_metrics.inc(EBADREPLY);
        core::ReplyResult result = core::makeReplyResult(kind, 0, statusCodeInt, detail);
        m_log.post(_("响应分类：%1 / %2")
                       .arg(core::replyKindName(result.kind),
                            core::failureCategoryName(result.category)));
        return result;
    }

    return core::makeReplyResult(core::ReplyKind::Ok, 0, statusCodeInt);
}

core::ReplyResult ReplyClassifier::classifyJsonBody(QNetworkReply *reply,
                                                     const core::ReplyResult &check,
                                                     QJsonDocument &jsonDoc, QVariantMap &varMap)
{
    QJsonParseError error;
    const QByteArray content = reply->readAll();
    const QByteArray contentType = reply->rawHeader(_("Content-Type").toLatin1());

    if (core::classifyContentType(contentType) == core::ReplyKind::NotJson) {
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

    jsonDoc = QJsonDocument::fromJson(content, &error);
    if (error.error != QJsonParseError::NoError || jsonDoc.isNull()) {
        const QString detail = QStringLiteral("服务器返回数据JSON解析错误，错误位置：%1，错误码：%2，错误描述：%3")
                                   .arg(error.offset).arg(error.error).arg(error.errorString());
        m_log.post(detail);
        // 响应体里可能带 passenger_id_no 这类证件号：只报长度，不落原文。
        m_metrics.inc(EBADREPLY);
        return core::makeReplyResult(core::ReplyKind::MalformedJson, 0,
                                     check.httpStatus, detail);
    }
    return check;
}

core::ReplyResult ReplyClassifier::parseJson(QNetworkReply *reply, QVariantMap &varMap)
{
    core::ReplyResult check = classify(reply);
    if (!check.isOk()) {
        return check;
    }
    QJsonDocument jsonDoc;
    const core::ReplyResult result = classifyJsonBody(reply, check, jsonDoc, varMap);
    if (!result.isOk()) {
        return result;
    }
    varMap = jsonDoc.toVariant().toMap();
    return check;
}

core::ReplyResult ReplyClassifier::parseJsonDocument(QNetworkReply *reply, QJsonDocument &doc,
                                                     QVariantMap &varMap)
{
    core::ReplyResult check = classify(reply);
    if (!check.isOk()) {
        return check;
    }
    const core::ReplyResult result = classifyJsonBody(reply, check, doc, varMap);
    if (!result.isOk()) {
        return result;
    }
    // 只物化顶层小字段：调用方仍按 varMap 读 status/messages/c_url，
    // 巨大的 data 节点留在 doc 里，交给专用解析器直接读取。
    const QJsonObject top = doc.object();
    varMap.insert(_("status"), top.value(QStringLiteral("status")).toVariant());
    varMap.insert(_("messages"), top.value(QStringLiteral("messages")).toVariant());
    varMap.insert(_("c_url"), top.value(QStringLiteral("c_url")).toVariant());
    return check;
}

} // namespace net::http
