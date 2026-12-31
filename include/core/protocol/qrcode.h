#ifndef CORE_PROTOCOL_QRCODE_H
#define CORE_PROTOCOL_QRCODE_H

#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QVariantMap>

namespace core {

// 扫码登录的二维码：一张图片 + 一个轮询用的标识。
//
// 失效场景：这里传的是整份 QVariantMap，界面自己去摸 "image"/"uuid" 两个字符串键；
// 键名写错只会静默拿到空值，界面还不知道自己拿到了什么。现在解析在 core
// 做一次，界面拿到的就是两个有类型的字段。
struct QrCodePayload {
    // 轮询扫码结果用的标识（服务端下发）。
    QString uuid;
    // 二维码图片（已从 base64 解码，界面直接交给 QPixmap::loadFromData）。
    QByteArray image;

    bool isEmpty() const { return uuid.isEmpty() || image.isEmpty(); }

    // 服务端回包 → 载荷。image 字段是 base64 文本，解码也在这里做。
    static QrCodePayload parse(const QVariantMap &payload)
    {
        QrCodePayload result;
        result.uuid = payload.value(QStringLiteral("uuid")).toString();
        result.image = QByteArray::fromBase64(payload.value(QStringLiteral("image")).toByteArray());
        return result;
    }
};

} // namespace core

Q_DECLARE_METATYPE(core::QrCodePayload)

#endif // CORE_PROTOCOL_QRCODE_H
