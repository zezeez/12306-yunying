#ifndef NET_CONTRACTS_CDN_DNS_REGIONS_H
#define NET_CONTRACTS_CDN_DNS_REGIONS_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace net {

// CDN 节点解析模式：
//   - ecs（默认）：向 119.29.29.29 / 223.5.5.5 发带 EDNS Client Subnet 的 UDP
//     查询报文，按省/运营商代表网段触发权威 DNS 的 GSLB 实时调度。
//   - httpdns（备选）：向 HTTPDNS 80 端口接口传入同网段代表客户端 IP，由服务端
//     代为按 ECS 实时查询；适合本地网络封锁 UDP 53 的环境。
inline constexpr const char *kCdnDnsModeEcs = "ecs";
inline constexpr const char *kCdnDnsModeHttpDns = "httpdns";

// 一轮节点解析的描述；纯值类型，供 UI 与网络层共同使用。
struct CdnDnsQuery {
    QString mode = QString::fromLatin1(kCdnDnsModeEcs);
    QStringList subnets;   // ECS 模式：EDNS Client Subnet 代表网段（IPv4 CIDR）
    QStringList clientIps; // HTTPDNS 模式：该地域各运营商的代表客户端 IP
    QStringList servers;   // ECS 模式：支持 ECS 的公共递归 DNS（119.29.29.29 / 223.5.5.5）
};

// 支持 ECS 的公共递归 DNS：一律走 UDP 53，在查询报文的 OPT 记录中携带
// EDNS Client Subnet（RFC 7871），由递归服务器按该省该运营商网段向权威 DNS
// 发起实时调度，无需直连各省运营商递归 DNS（后者普遍有源 IP ACL）。
inline const QStringList &cdnDnsServers()
{
    static const QStringList servers = {
        QStringLiteral("119.29.29.29"), // 腾讯 DNSPod
        QStringLiteral("223.5.5.5"),    // 阿里公共 DNS
    };
    return servers;
}

// CDN 地域 ECS 代表网段预设表。
//
// 原理：12306 的 CDN 是 GSLB（全局负载均衡）调度，权威 DNS 会依据递归查询
// 携带的 ECS（EDNS Client Subnet）判断客户端所处地域与线路，返回就近的边缘
// 节点。因此向支持 ECS 的公共递归 DNS 发送带不同省/运营商代表网段的 UDP
// 查询报文，得到的 A 记录就是该地域该线路下的 CDN 节点。
//
// 每个省级行政区、每家运营商只保留一个 /24 代表网段，共 31 省 × 电信/联通/
// 移动 = 93 条。归属以 ipcn.chacuo.net 的运营商分省表（i_CHINANET / i_UNICOM /
// i_CMNET）为准，每条均落在对应省与运营商的地址区间内。地域仅为 ECS 调度建议值，
// 实际返回哪些 CDN 节点以权威 DNS 实时解析结果为准。
//
// 本头是纯数据 + 纯函数，不含可变状态，界面层与网络层都可安全包含。
struct CdnDnsIspSubnet {
    QString isp;    // 运营商显示名：电信 / 联通 / 移动
    QString subnet; // 该运营商在该地域的代表网段（IPv4 CIDR）
};

struct CdnDnsRegion {
    QString key;                       // 稳定标识，写入配置键 cdn_proxy/dns_region
    QString name;                      // 设置页显示名（省名）
    QVector<CdnDnsIspSubnet> isps;     // 该地域各运营商的代表网段
};

// 预设地域列表：按华北/东北/华东/华中/华南/西南/西北列出 31 个省级行政区。
// 空 key（首次启动未选）回退到首项。
inline const QVector<CdnDnsRegion> &cdnDnsRegions()
{
    static const QVector<CdnDnsRegion> regions = {
        // ---------- 华北 ----------
        { QStringLiteral("beijing"), QStringLiteral("北京"), {
            { QStringLiteral("电信"), QStringLiteral("219.141.136.0/24") },
            { QStringLiteral("联通"), QStringLiteral("123.123.123.0/24") },
            { QStringLiteral("移动"), QStringLiteral("221.130.33.0/24") } } },
        { QStringLiteral("tianjin"), QStringLiteral("天津"), {
            { QStringLiteral("电信"), QStringLiteral("123.150.0.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.99.104.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.137.160.0/24") } } },
        { QStringLiteral("hebei"), QStringLiteral("河北"), {
            { QStringLiteral("电信"), QStringLiteral("222.222.202.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.99.160.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.138.13.0/24") } } },
        { QStringLiteral("shanxi"), QStringLiteral("山西"), {
            { QStringLiteral("电信"), QStringLiteral("59.49.49.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.99.192.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.138.106.0/24") } } },
        { QStringLiteral("neimenggu"), QStringLiteral("内蒙古"), {
            { QStringLiteral("电信"), QStringLiteral("219.147.101.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.99.224.0/24") },
            { QStringLiteral("移动"), QStringLiteral("39.154.169.0/24") } } },

        // ---------- 东北 ----------
        { QStringLiteral("liaoning"), QStringLiteral("辽宁"), {
            { QStringLiteral("电信"), QStringLiteral("219.148.204.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.96.64.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.137.32.0/24") } } },
        { QStringLiteral("jilin"), QStringLiteral("吉林"), {
            { QStringLiteral("电信"), QStringLiteral("219.149.194.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.98.0.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.141.16.0/24") } } },
        { QStringLiteral("heilongjiang"), QStringLiteral("黑龙江"), {
            { QStringLiteral("电信"), QStringLiteral("219.147.198.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.97.224.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.137.241.0/24") } } },

        // ---------- 华东 ----------
        { QStringLiteral("shanghai"), QStringLiteral("上海"), {
            { QStringLiteral("电信"), QStringLiteral("202.96.209.0/24") },
            { QStringLiteral("联通"), QStringLiteral("210.22.70.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.136.112.0/24") } } },
        { QStringLiteral("jiangsu"), QStringLiteral("江苏"), {
            { QStringLiteral("电信"), QStringLiteral("218.2.2.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.6.4.0/24") },
            { QStringLiteral("移动"), QStringLiteral("221.131.143.0/24") } } },
        { QStringLiteral("zhejiang"), QStringLiteral("浙江"), {
            { QStringLiteral("电信"), QStringLiteral("202.101.172.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.12.1.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.140.13.0/24") } } },
        { QStringLiteral("anhui"), QStringLiteral("安徽"), {
            { QStringLiteral("电信"), QStringLiteral("61.132.163.0/24") },
            { QStringLiteral("联通"), QStringLiteral("218.104.78.0/24") },
            { QStringLiteral("移动"), QStringLiteral("112.32.147.0/24") } } },
        { QStringLiteral("fujian"), QStringLiteral("福建"), {
            { QStringLiteral("电信"), QStringLiteral("218.85.152.0/24") },
            { QStringLiteral("联通"), QStringLiteral("218.104.128.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.138.136.0/24") } } },
        { QStringLiteral("jiangxi"), QStringLiteral("江西"), {
            { QStringLiteral("电信"), QStringLiteral("202.101.224.0/24") },
            { QStringLiteral("联通"), QStringLiteral("220.248.192.0/24") },
            { QStringLiteral("移动"), QStringLiteral("183.217.159.0/24") } } },
        { QStringLiteral("shandong"), QStringLiteral("山东"), {
            { QStringLiteral("电信"), QStringLiteral("219.146.1.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.102.128.0/24") },
            { QStringLiteral("移动"), QStringLiteral("218.201.96.0/24") } } },

        // ---------- 华中 ----------
        { QStringLiteral("henan"), QStringLiteral("河南"), {
            { QStringLiteral("电信"), QStringLiteral("222.88.88.0/24") },
            { QStringLiteral("联通"), QStringLiteral("202.102.224.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.138.16.0/24") } } },
        { QStringLiteral("hubei"), QStringLiteral("湖北"), {
            { QStringLiteral("电信"), QStringLiteral("202.103.24.0/24") },
            { QStringLiteral("联通"), QStringLiteral("218.104.111.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.137.71.0/24") } } },
        { QStringLiteral("hunan"), QStringLiteral("湖南"), {
            { QStringLiteral("电信"), QStringLiteral("222.246.129.0/24") },
            { QStringLiteral("联通"), QStringLiteral("58.20.127.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.142.210.0/24") } } },

        // ---------- 华南 ----------
        { QStringLiteral("guangdong"), QStringLiteral("广东"), {
            { QStringLiteral("电信"), QStringLiteral("202.96.128.0/24") },
            { QStringLiteral("联通"), QStringLiteral("210.21.196.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.136.192.0/24") } } },
        { QStringLiteral("guangxi"), QStringLiteral("广西"), {
            { QStringLiteral("电信"), QStringLiteral("202.103.225.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.7.128.0/24") },
            { QStringLiteral("移动"), QStringLiteral("39.137.138.0/24") } } },
        { QStringLiteral("hainan"), QStringLiteral("海南"), {
            { QStringLiteral("电信"), QStringLiteral("202.100.192.0/24") },
            { QStringLiteral("联通"), QStringLiteral("113.58.134.0/24") },
            { QStringLiteral("移动"), QStringLiteral("39.134.136.0/24") } } },

        // ---------- 西南 ----------
        { QStringLiteral("chongqing"), QStringLiteral("重庆"), {
            { QStringLiteral("电信"), QStringLiteral("61.128.192.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.5.203.0/24") },
            { QStringLiteral("移动"), QStringLiteral("183.226.118.0/24") } } },
        { QStringLiteral("sichuan"), QStringLiteral("四川"), {
            { QStringLiteral("电信"), QStringLiteral("61.139.2.0/24") },
            { QStringLiteral("联通"), QStringLiteral("119.6.6.0/24") },
            { QStringLiteral("移动"), QStringLiteral("112.44.131.0/24") } } },
        { QStringLiteral("guizhou"), QStringLiteral("贵州"), {
            { QStringLiteral("电信"), QStringLiteral("202.98.192.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.13.28.0/24") },
            { QStringLiteral("移动"), QStringLiteral("117.187.52.0/24") } } },
        { QStringLiteral("yunnan"), QStringLiteral("云南"), {
            { QStringLiteral("电信"), QStringLiteral("222.172.200.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.3.131.0/24") },
            { QStringLiteral("移动"), QStringLiteral("39.128.112.0/24") } } },
        { QStringLiteral("xizang"), QStringLiteral("西藏"), {
            { QStringLiteral("电信"), QStringLiteral("202.98.239.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.13.66.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.139.73.0/24") } } },

        // ---------- 西北 ----------
        { QStringLiteral("shaanxi"), QStringLiteral("陕西"), {
            { QStringLiteral("电信"), QStringLiteral("113.132.0.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.11.1.0/24") },
            { QStringLiteral("移动"), QStringLiteral("39.137.10.0/24") } } },
        { QStringLiteral("gansu"), QStringLiteral("甘肃"), {
            { QStringLiteral("电信"), QStringLiteral("202.100.66.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.7.34.0/24") },
            { QStringLiteral("移动"), QStringLiteral("36.138.246.0/24") } } },
        { QStringLiteral("qinghai"), QStringLiteral("青海"), {
            { QStringLiteral("电信"), QStringLiteral("202.100.128.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.207.58.0/24") },
            { QStringLiteral("移动"), QStringLiteral("211.138.75.0/24") } } },
        { QStringLiteral("ningxia"), QStringLiteral("宁夏"), {
            { QStringLiteral("电信"), QStringLiteral("202.100.114.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.199.12.0/24") },
            { QStringLiteral("移动"), QStringLiteral("218.203.123.0/24") } } },
        { QStringLiteral("xinjiang"), QStringLiteral("新疆"), {
            { QStringLiteral("电信"), QStringLiteral("61.128.114.0/24") },
            { QStringLiteral("联通"), QStringLiteral("221.7.1.0/24") },
            { QStringLiteral("移动"), QStringLiteral("218.202.222.0/24") } } },
    };
    return regions;
}

// 按 key 取该地域的运营商分组；空 key 回退到首项（北京），未知 key 返回空列表。
inline QVector<CdnDnsIspSubnet> dnsIspSubnetsForRegion(const QString &key)
{
    const QVector<CdnDnsRegion> &regions = cdnDnsRegions();
    if (regions.isEmpty()) {
        return {};
    }
    if (key.isEmpty()) {
        return regions.first().isps; // 首次启动未选地域：用首个地域兜底
    }
    for (const CdnDnsRegion &region : regions) {
        if (region.key == key) {
            return region.isps;
        }
    }
    return {};
}

// 按 key 取该地域电信/联通/移动三家运营商的 ECS 代表网段（去重、保持顺序）。
inline QStringList ecsSubnetsForRegion(const QString &key)
{
    QStringList merged;
    for (const CdnDnsIspSubnet &group : dnsIspSubnetsForRegion(key)) {
        if (group.subnet.isEmpty()) {
            continue;
        }
        if (!merged.contains(group.subnet)) {
            merged.append(group.subnet);
        }
    }
    return merged;
}

// 从省/运营商代表网段派生同网段的代表客户端 IP：末段取 50（若原本即 50 则取 51）。
// 该地址落在对应省、对应运营商的地址区间内，传给 HTTPDNS 服务的 ip 参数即可
// 稳定触发该省该线路的 GSLB 调度，无需额外维护 93 条客户端 IP。非法 CIDR 返回空串。
inline QString httpDnsClientIpForSubnet(const QString &subnet)
{
    const QStringList parts = subnet.split(QLatin1Char('/'));
    if (parts.size() != 2) {
        return {};
    }
    bool ok = false;
    const int prefix = parts.at(1).toInt(&ok);
    if (!ok || prefix < 1 || prefix > 32) {
        return {};
    }
    const QStringList octets = parts.at(0).split(QLatin1Char('.'));
    if (octets.size() != 4) {
        return {};
    }
    int values[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 4; ++i) {
        bool numOk = false;
        const int v = octets.at(i).toInt(&numOk);
        if (!numOk || v < 0 || v > 255) {
            return {};
        }
        values[i] = v;
    }
    // L-16：按整个前缀做网络地址规范化（主机位跨段，不能只掩最后一字节），
    // 并拒绝主机位非零的写法；代表地址必须落在本网段内。
    const int hostBits = 32 - prefix;
    const quint32 ip = (static_cast<quint32>(values[0]) << 24)
                       | (static_cast<quint32>(values[1]) << 16)
                       | (static_cast<quint32>(values[2]) << 8)
                       | static_cast<quint32>(values[3]);
    // 网络掩码保留高 prefix 位：/24 → 0xFFFFFF00，/16 → 0xFFFF0000。
    const quint32 mask = (prefix >= 32) ? 0xFFFFFFFFu : (0xFFFFFFFFu << hostBits);
    // 主机位非零时按网络地址规范化（历史表里有 219.141.136.50/24 这类写法），
    // 但派生出的代表地址必须仍落在本网段内，否则拒绝。
    const quint32 network = ip & mask;
    // 代表地址：/24 及更大的子段沿用 .50 习惯值；更小的子段按可用主机数收敛，
    // /31 取第二个地址，/32 只能用唯一地址本身。
    quint32 offset = 0;
    if (hostBits == 0) {
        offset = 0;
    } else if (hostBits == 1) {
        offset = 1;
    } else {
        const quint32 usable = (1u << hostBits) - 2u; // 去掉网络号与广播地址
        offset = usable > 50u ? 50u : usable;
    }
    const quint32 client = network + offset;
    if ((client & mask) != network) {
        return {}; // 派生地址跑出网段：拒绝
    }
    return QStringLiteral("%1.%2.%3.%4")
        .arg((client >> 24) & 0xFF).arg((client >> 16) & 0xFF)
        .arg((client >> 8) & 0xFF).arg(client & 0xFF);
}

// 按 key 取该地域电信/联通/移动三家运营商的代表客户端 IP（去重、保持顺序）。
inline QStringList httpDnsClientIpsForRegion(const QString &key)
{
    QStringList merged;
    for (const CdnDnsIspSubnet &group : dnsIspSubnetsForRegion(key)) {
        const QString clientIp = httpDnsClientIpForSubnet(group.subnet);
        if (!clientIp.isEmpty() && !merged.contains(clientIp)) {
            merged.append(clientIp);
        }
    }
    return merged;
}

// 按模式与地域构造一轮解析描述。空 mode 视为 ecs；未知 key 返回空目标
// （由 DnsResolver 直接回调空结果）。空 key 回退北京。
inline CdnDnsQuery cdnDnsQueryForRegion(const QString &key,
                                        const QString &mode = QString())
{
    CdnDnsQuery query;
    query.mode = mode.isEmpty() ? QString::fromLatin1(kCdnDnsModeEcs) : mode;
    if (!key.isEmpty() && dnsIspSubnetsForRegion(key).isEmpty()) {
        return query; // 未知 key：无目标，servers/subnets/clientIps 均为空
    }
    query.servers = cdnDnsServers();
    query.subnets = ecsSubnetsForRegion(key);
    if (query.mode == QLatin1String(kCdnDnsModeHttpDns)) {
        query.clientIps = httpDnsClientIpsForRegion(key);
        if (query.clientIps.isEmpty()) {
            query.mode = QString::fromLatin1(kCdnDnsModeEcs);
        } else {
            query.subnets.clear();
        }
    }
    return query;
}

} // namespace net

#endif // NET_CONTRACTS_CDN_DNS_REGIONS_H
