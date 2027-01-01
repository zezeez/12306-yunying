#ifndef CORE_DOMAIN_NOTIFY_SETTING_H
#define CORE_DOMAIN_NOTIFY_SETTING_H

#include <QString>
#include <QVector>

// 出票通知：邮件、微信与 Webhook。
//
// 注意 authCode / sendKey / webhook url 是用户自己的凭据，落盘时由
// core::SecretCodec 保护；这里只描述"要通知到哪里、怎么通知"。

// Webhook 请求体的格式标识（落盘到 webhook_notify/format）。
namespace WebhookFormat {
inline constexpr char kGeneric[] = "generic";
// 企业微信与钉钉群机器人共用 {"msgtype":"text","text":{"content":...}}。
inline constexpr char kWeCom[] = "wecom";
inline constexpr char kFeishu[] = "feishu";
} // namespace WebhookFormat

struct EmailNofity {
    bool notifyEmailEnable = false;
    QString senderEmailAddress;
    QString authCode;
    QVector<QString> receiverEmailAddress;
    QString emailServer;
    quint16 emailPort = 465;
    bool enableSsl = true;
    bool keepAuthCode = true;
    bool advanceMode = false;
};

struct WxNotify {
    bool enable = false;
    bool keepSendKey = true;
    QString sendKey;
};

// 通用 Webhook：向用户填写的 URL POST 一段 JSON。
// url 内通常携带群机器人令牌，按秘密字段处理并支持"记住"开关。
struct WebhookNotify {
    bool enable = false;
    bool keepUrl = true;
    QString url;
    QString format = QString::fromLatin1(WebhookFormat::kGeneric);
};

struct NotifySetting {
    struct EmailNofity emailNotify;
    struct WxNotify wxNotify;
    struct WebhookNotify webhookNotify;
};

#endif // CORE_DOMAIN_NOTIFY_SETTING_H
