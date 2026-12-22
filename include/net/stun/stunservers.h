#ifndef NET_STUN_STUNSERVERS_H
#define NET_STUN_STUNSERVERS_H

// 默认 STUN 服务器清单，net 域组件与独立验证工具共用，避免两边漂移。
// 顺序即故障转移顺序：国内网络下 Google 域名常常解析失败或不可达，若把五个
// Google 域名排在前面，会在 DNS 阶段耗尽整次查询预算，后面的国内服务器根本没有
// 机会被尝试。因此把国内可达的哔哩哔哩、Cloudflare 放到最前；小米的
// stun.miwifi.com 会间歇丢 UDP 包，仍放在最后兜底。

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
        // stun:stun.chat.bilibili.com:3478 —— 只存 host/port，scheme 不进 DNS 解析。
        // 国内可达的服务器排在最前，避免 Google 域名在 DNS 阶段耗尽预算。
        { QStringLiteral("stun.chat.bilibili.com"), 3478 },
        { QStringLiteral("stun.cloudflare.com"), 3478 },
        { QStringLiteral("stun.miwifi.com"), 3478 },
        { QStringLiteral("stun.l.google.com"), 19302 },
        { QStringLiteral("stun1.l.google.com"), 19302 },
        { QStringLiteral("stun2.l.google.com"), 19302 },
        { QStringLiteral("stun3.l.google.com"), 19302 },
        { QStringLiteral("stun4.l.google.com"), 19302 },
    };
}

} // namespace stun
} // namespace net

#endif // NET_STUN_STUNSERVERS_H
