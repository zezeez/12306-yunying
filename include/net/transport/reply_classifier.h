#ifndef NET_REPLY_CLASSIFIER_H
#define NET_REPLY_CLASSIFIER_H

#include "core/log/log_bus.h"
#include "core/protocol/http_reply.h"
#include "net/common/netmetrics.h"
#include "net/transport/rtt_tracker.h"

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

private:
    NetMetrics &m_metrics;
    core::LogBus &m_log;
    RttTracker &m_rtt;
};

} // namespace net::http

#endif // NET_REPLY_CLASSIFIER_H
