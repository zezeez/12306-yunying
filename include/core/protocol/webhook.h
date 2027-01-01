#ifndef CORE_PROTOCOL_WEBHOOK_H
#define CORE_PROTOCOL_WEBHOOK_H

#include <QMetaType>
#include <QString>

namespace core {

// 一次 Webhook 投递的回执。
//
// 与微信通知一样由发起方分配 requestId：迟到回包只影响发起它的那一轮，
// 不串到后续测试发送或出票通知。载荷是值类型，界面不再解析 HTTP 细节。
struct WebhookReply {
    // 发起方分配并随回包原样带回的请求号。
    quint64 requestId = 0;
    // HTTP 2xx 且无网络错误。
    bool ok = false;
    // HTTP 状态码；网络层失败时为 0。
    int httpStatus = 0;
    // 失败时的简短原因（不包含 URL 查询串等凭据）。
    QString errorText;
};

} // namespace core

Q_DECLARE_METATYPE(core::WebhookReply)

#endif // CORE_PROTOCOL_WEBHOOK_H
