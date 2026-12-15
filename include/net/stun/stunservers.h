#ifndef NET_STUN_STUNSERVERS_H
#define NET_STUN_STUNSERVERS_H

// 默认 STUN 服务器清单，net 域组件与独立验证工具共用，避免两边漂移。
// 顺序即故障转移顺序：Google 的五个域名与 Cloudflare 回包快且稳定，放在前面；
// 小米的 stun.miwifi.com 会间歇丢 UDP 包，放在最后兜底。

#include <QList>
#include <QString>
#include <QtGlobal>

namespace net {
namespace stun {

struct ServerSpec {
    QString host;
    quint16 port;
};

// 每次调用返回一份副本，调用方可以自由改写用于测试或定制。
inline QList<ServerSpec> defaultServers()
{
    return QList<ServerSpec>{
        { QStringLiteral("stun.l.google.com"), 19302 },
        { QStringLiteral("stun1.l.google.com"), 19302 },
        { QStringLiteral("stun2.l.google.com"), 19302 },
        { QStringLiteral("stun3.l.google.com"), 19302 },
        { QStringLiteral("stun4.l.google.com"), 19302 },
        { QStringLiteral("stun.cloudflare.com"), 3478 },
        // stun:stun.chat.bilibili.com:3478 —— 只存 host/port，scheme 不进 DNS 解析。
        { QStringLiteral("stun.chat.bilibili.com"), 3478 },
        { QStringLiteral("stun.miwifi.com"), 3478 },
    };
}

} // namespace stun
} // namespace net

#endif // NET_STUN_STUNSERVERS_H
