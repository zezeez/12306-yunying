#ifndef NET_REPLY_CLASSIFIER_H
#define NET_REPLY_CLASSIFIER_H

#include "core/log/log_bus.h"
#include "core/protocol/http_reply.h"
#include "net/common/netmetrics.h"
#include "net/transport/rtt_tracker.h"

#include <QJsonDocument>
#include <QVariantMap>

namespace net::http {

// 统一响应结论：把传输错误 / 重定向 / HTTP 状态 / JSON 解析的分类从传输层里
// 拆出来。判定规则只有一份，HttpTransport 上的 checkResult/replyIsOk 只是转发。
class ReplyClassifier
{
public:
    ReplyClassifier(NetMetrics &metrics, core::LogBus &log, RttTracker &rtt);

    core::ReplyResult classify(QNetworkReply *reply);
    // 只在传输层 Ok 时解析 JSON 并填充 varMap；非 Ok/Redirect 不解析 body。
    core::ReplyResult parseJson(QNetworkReply *reply, QVariantMap &varMap);

    // 余票查询专用：与 parseJson 共用全部分类逻辑（transport/redirect/http/
    // 非 JSON/JSON 错误/限流），只在成功路径把 QJsonDocument 原样交出，
    // 避免把巨大的 data.result/data.map 整树转成 QVariant。
    // varMap 仍填顶层小字段（status/messages/c_url 等调用方仍要读），
    // 但不含 data 节点——调用方用 doc 直接解析 data。
    core::ReplyResult parseJsonDocument(QNetworkReply *reply, QJsonDocument &doc,
                                        QVariantMap &varMap);

private:
    // 共用分类主体：读 body、判非 JSON/JSON 错误、填 varMap 的载荷与错误分类。
    // 成功时返回 Ok 并给出 jsonDoc；失败时 varMap 按既有规则填充。
    core::ReplyResult classifyJsonBody(QNetworkReply *reply, const core::ReplyResult &check,
                                       QJsonDocument &jsonDoc, QVariantMap &varMap);

    NetMetrics &m_metrics;
    core::LogBus &m_log;
    RttTracker &m_rtt;
};

} // namespace net::http

#endif // NET_REPLY_CLASSIFIER_H
