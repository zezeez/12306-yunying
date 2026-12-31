#ifndef CORE_PROTOCOL_WXNOTIFY_H
#define CORE_PROTOCOL_WXNOTIFY_H

#include <QByteArray>
#include <QJsonDocument>
#include <QMetaType>
#include <QString>
#include <QVariantMap>

namespace core {

// 微信通知发送的回执。
//
// 失效场景：界面拿的是整份 QVariantMap，再自己去摸 "data" → "errno"/"error"/
// "pushid"/"readkey"。键名拼错只会静默拿到空串，现在这些字段有名字有类型。
struct WxNotifyReply {
    // 发起方给这次通知分配的请求号；回包只接受同号，避免迟到回执串到新一轮。
    quint64 requestId = 0;
    // 服务端 errno：0 表示发送已被受理。
    int errorCode = 0;
    QString errorText;
    // 轮询发送状态用的两个凭据。
    QString pushId;
    QString readKey;

    static WxNotifyReply parse(const QVariantMap &payload)
    {
        const QVariantMap body = payload.value(QStringLiteral("data")).toMap();
        WxNotifyReply result;
        result.errorCode = body.value(QStringLiteral("errno")).toInt();
        result.errorText = body.value(QStringLiteral("error")).toString();
        result.pushId = body.value(QStringLiteral("pushid")).toString();
        result.readKey = body.value(QStringLiteral("readkey")).toString();
        return result;
    }
};

// 微信通知发送状态。
//
// 服务端把状态塞在 wxstatus 字段里（它自己又是一段 JSON），失效场景：界面解析
// 两层 map + 一层 JSON。现在 core 解到只剩事实：状态码与状态说明。
struct WxNotifyStatus {
    // 与发送回执同一请求号：状态查询的迟到回包不得污染后续通知。
    quint64 requestId = 0;
    // 服务端 errno：0 表示这次查询本身成功。
    int errorCode = 0;
    QString errorText;

    // 服务端有没有给出状态内容。false 表示状态未知（没有 wxstatus 字段）。
    bool hasStatus = false;
    // wxstatus 是否是一段可解析的 JSON。false 且 hasStatus 为 true 表示格式坏了。
    bool statusParsed = false;
    // wxstatus 里的 errcode / errmsg。
    int statusCode = 0;
    QString statusText;

    static WxNotifyStatus parse(const QVariantMap &payload)
    {
        const QVariantMap body = payload.value(QStringLiteral("data")).toMap();
        WxNotifyStatus result;
        result.errorCode = body.value(QStringLiteral("errno")).toInt();
        result.errorText = body.value(QStringLiteral("error")).toString();

        const QByteArray raw = body.value(QStringLiteral("wxstatus")).toByteArray();
        if (raw.isEmpty()) {
            return result;
        }
        result.hasStatus = true;
        // 解析失败时 QJsonDocument::fromJson 返回空文档：格式坏了与"内容是 null"
        // 都归到"状态不可读"，不需要再区分。
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (doc.isNull()) {
            return result;
        }
        result.statusParsed = true;
        const QVariantMap status = doc.toVariant().toMap();
        result.statusCode = status.value(QStringLiteral("errcode")).toInt();
        result.statusText = status.value(QStringLiteral("errmsg")).toString();
        return result;
    }
};

} // namespace core

Q_DECLARE_METATYPE(core::WxNotifyReply)
Q_DECLARE_METATYPE(core::WxNotifyStatus)

#endif // CORE_PROTOCOL_WXNOTIFY_H
