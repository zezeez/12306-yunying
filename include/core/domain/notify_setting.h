#ifndef CORE_DOMAIN_NOTIFY_SETTING_H
#define CORE_DOMAIN_NOTIFY_SETTING_H

#include <QString>
#include <QVector>

// 出票通知：邮件与微信。
//
// 注意 authCode / sendKey 是用户自己的凭据，落盘时由 core::SecretCodec 保护，
// 这里只描述"要通知到哪里、怎么通知"。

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

struct NotifySetting {
    struct EmailNofity emailNotify;
    struct WxNotify wxNotify;
};

#endif // CORE_DOMAIN_NOTIFY_SETTING_H
