#ifndef NET_STUN_STUNPROTOCOL_H
#define NET_STUN_STUNPROTOCOL_H

// STUN (RFC 5389 / RFC 8489) 消息编解码，header-only 供 net 域与独立验证工具共用。
// 只依赖 QtCore，不持有任何状态、不碰 socket——收发与线程策略由调用方决定。

#include <QByteArray>
#include <QHostAddress>
#include <QString>
#include <QStringList>

#include <cstdint>

namespace net {
namespace stun {

// RFC 5389 §6：Magic Cookie 固定值，同时也是 XOR 混淆的高 16 位来源。
inline constexpr quint32 kMagicCookie = 0x2112A442u;
inline constexpr quint16 kBindingRequest = 0x0001;
inline constexpr quint16 kBindingSuccess = 0x0101;
inline constexpr quint16 kBindingError = 0x0111;
inline constexpr quint16 kAttrMappedAddress = 0x0001;
inline constexpr quint16 kAttrErrorCode = 0x0009;
inline constexpr quint16 kAttrXorMappedAddress = 0x0020;
inline constexpr int kHeaderSize = 20;

// ---- 网络字节序读写 ------------------------------------------------------

inline void appendU16(QByteArray &buf, quint16 value)
{
    buf.append(static_cast<char>((value >> 8) & 0xFF));
    buf.append(static_cast<char>(value & 0xFF));
}

inline void appendU32(QByteArray &buf, quint32 value)
{
    buf.append(static_cast<char>((value >> 24) & 0xFF));
    buf.append(static_cast<char>((value >> 16) & 0xFF));
    buf.append(static_cast<char>((value >> 8) & 0xFF));
    buf.append(static_cast<char>(value & 0xFF));
}

inline quint16 readU16(const QByteArray &buf, int offset)
{
    return static_cast<quint16>((static_cast<quint8>(buf[offset]) << 8)
                                | static_cast<quint8>(buf[offset + 1]));
}

inline quint32 readU32(const QByteArray &buf, int offset)
{
    return (static_cast<quint32>(static_cast<quint8>(buf[offset])) << 24)
           | (static_cast<quint32>(static_cast<quint8>(buf[offset + 1])) << 16)
           | (static_cast<quint32>(static_cast<quint8>(buf[offset + 2])) << 8)
           | static_cast<quint32>(static_cast<quint8>(buf[offset + 3]));
}

// ---- 请求构造 ------------------------------------------------------------

// 生成 20 字节 Binding Request（无属性）。txid 由调用方提供的随机源填充，
// 便于回包校验；函数本身不引入随机数依赖，方便离线向量测试。
inline QByteArray buildBindingRequest(const QByteArray &txid)
{
    QByteArray request;
    request.reserve(kHeaderSize);
    appendU16(request, kBindingRequest);
    appendU16(request, 0); // 无属性
    appendU32(request, kMagicCookie);
    request.append(txid.left(12));
    return request;
}

// ---- 响应解析 ------------------------------------------------------------

struct ParsedResponse
{
    bool ok = false;
    QString error;
    quint16 type = 0;
    QHostAddress address;
    quint16 port = 0;
    QString addressSource;
    QStringList attributes;
    int errorCode = 0;
    QString errorReason;
};

// 严格校验响应：长度、magic cookie、transaction id、消息类型、属性边界。
// 只有成功解析出映射地址才置 ok。txid 必须与请求一致，否则判定为伪造/错配。
inline ParsedResponse parseResponse(const QByteArray &data, const QByteArray &expectedTxid)
{
    ParsedResponse result;
    if (data.size() < kHeaderSize) {
        result.error = QStringLiteral("response shorter than 20-byte STUN header");
        return result;
    }

    result.type = readU16(data, 0);
    const quint16 bodyLength = readU16(data, 2);
    const quint32 cookie = readU32(data, 4);
    const QByteArray txid = data.mid(8, 12);

    if (cookie != kMagicCookie) {
        result.error = QStringLiteral("magic cookie mismatch (got 0x%1)")
                           .arg(cookie, 8, 16, QLatin1Char('0'));
        return result;
    }
    if (txid != expectedTxid.left(12)) {
        result.error = QStringLiteral("transaction id mismatch");
        return result;
    }
    if ((bodyLength % 4) != 0) {
        result.error = QStringLiteral("body length is not a multiple of 4");
        return result;
    }
    if (data.size() < kHeaderSize + bodyLength) {
        result.error = QStringLiteral("truncated response body");
        return result;
    }

    int pos = kHeaderSize;
    const int end = kHeaderSize + bodyLength;
    bool haveXor = false;
    bool haveMapped = false;

    while (pos + 4 <= end) {
        const quint16 attrType = readU16(data, pos);
        const quint16 attrLength = readU16(data, pos + 2);
        const int valuePos = pos + 4;
        if (valuePos + attrLength > end) {
            result.error = QStringLiteral("attribute overruns message body");
            return result;
        }
        const QByteArray value = data.mid(valuePos, attrLength);
        result.attributes.append(QStringLiteral("0x%1").arg(attrType, 4, 16, QLatin1Char('0')));

        if (attrType == kAttrErrorCode && attrLength >= 4) {
            result.errorCode = (static_cast<quint8>(value[2]) & 0x07) * 100
                               + static_cast<quint8>(value[3]);
            result.errorReason = QString::fromUtf8(value.mid(4));
        }

        if (attrType == kAttrXorMappedAddress && attrLength >= 8 && !haveXor && !haveMapped) {
            const quint8 family = static_cast<quint8>(value[1]);
            const quint16 port = static_cast<quint16>(readU16(value, 2)
                                 ^ static_cast<quint16>(kMagicCookie >> 16));
            if (family == 0x01) {
                result.address = QHostAddress(readU32(value, 4) ^ kMagicCookie);
                result.port = port;
                result.addressSource = QStringLiteral("XOR-MAPPED-ADDRESS");
                haveXor = true;
            } else if (family == 0x02 && attrLength >= 20) {
                QByteArray mask;
                mask.reserve(16);
                appendU32(mask, kMagicCookie);
                mask.append(expectedTxid.left(12)); // IPv6 掩码 = cookie(4) + txid(12)
                QByteArray ip(16, Qt::Uninitialized);
                for (int i = 0; i < 16; ++i) {
                    ip[i] = static_cast<char>(static_cast<quint8>(value[4 + i])
                                              ^ static_cast<quint8>(mask[i]));
                }
                result.address = QHostAddress(reinterpret_cast<const quint8 *>(ip.constData()));
                result.port = port;
                result.addressSource = QStringLiteral("XOR-MAPPED-ADDRESS");
                haveXor = true;
            }
        } else if (attrType == kAttrMappedAddress && attrLength >= 8 && !haveMapped && !haveXor) {
            const quint8 family = static_cast<quint8>(value[1]);
            if (family == 0x01) {
                result.address = QHostAddress(readU32(value, 4));
                result.port = static_cast<quint16>(readU16(value, 2));
                result.addressSource = QStringLiteral("MAPPED-ADDRESS");
                haveMapped = true;
            }
        }

        pos = valuePos + ((attrLength + 3) & ~3); // 属性按 4 字节对齐
    }

    if (result.type == kBindingError) {
        result.error = QStringLiteral("STUN error response %1: %2")
                           .arg(result.errorCode).arg(result.errorReason);
        return result;
    }
    if (result.type != kBindingSuccess) {
        result.error = QStringLiteral("unexpected message type 0x%1")
                           .arg(result.type, 4, 16, QLatin1Char('0'));
        return result;
    }
    if (!haveXor && !haveMapped) {
        result.error = QStringLiteral("no XOR-MAPPED-ADDRESS / MAPPED-ADDRESS attribute");
        return result;
    }

    result.ok = true;
    return result;
}

} // namespace stun
} // namespace net

#endif // NET_STUN_STUNPROTOCOL_H
