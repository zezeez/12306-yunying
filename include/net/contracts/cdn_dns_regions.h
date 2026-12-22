#ifndef NET_CONTRACTS_CDN_DNS_REGIONS_H
#define NET_CONTRACTS_CDN_DNS_REGIONS_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace net {

// CDN 节点解析模式：
//   - httpdns（默认）：走 HTTP 80 向公共 HTTPDNS 服务传入该省该运营商的代表
//     客户端 IP，由服务端按 ECS 实时向权威 DNS 查询。不受本地网络对运营商
//     递归 DNS UDP 53 的 ACL 限制，也不依赖静态节点清单。
//   - udp（高级）：直连该地域运营商递归 DNS 的 UDP 53。仅在所处网络允许
//     直连对应运营商 DNS 时可用（如家用宽带），否则会全部超时。
inline constexpr const char *kCdnDnsModeHttpDns = "httpdns";
inline constexpr const char *kCdnDnsModeUdp = "udp";

// 一轮节点解析的描述；纯值类型，供 UI 与网络层共同使用。
struct CdnDnsQuery {
    QString mode = QString::fromLatin1(kCdnDnsModeHttpDns);
    QStringList clientIps; // HTTPDNS 模式：该地域各运营商的代表客户端 IP
    QStringList servers;   // UDP 模式：该地域递归 DNS 服务器
};

// CDN 地域 DNS 预设表。
//
// 原理：12306 的 CDN 是 GSLB（全局负载均衡）调度，权威 DNS 会依据递归 DNS
// 的出口 IP 判断地域，返回就近的边缘节点。因此向不同地域、不同运营商的递归
// DNS 查询 kyfw.12306.cn，得到的 A 记录就是该地域该线路下的 CDN 节点。
// 设置页让用户先选地域（省），再用该省电信/联通/移动三家 DNS 一起解析，
// 把结果加入节点列表。
//
// 数据来源：公开第三方汇总（i5p / 路由网 / DNS 安全网 / dns110 等）多源交叉，
// 取多数一致者；运营商 DNS 会随网络调整，个别条目使用前建议实测。
//
// 本头是纯数据 + 纯函数，不含可变状态，界面层与网络层都可安全包含。
struct CdnDnsIspServers {
    QString isp;         // 运营商显示名：电信 / 联通 / 移动 / 海外
    QStringList servers; // 该运营商在该地域的递归 DNS（首选在前）
};

struct CdnDnsRegion {
    QString key;                       // 稳定标识，写入配置键 cdn_proxy/dns_region
    QString name;                      // 设置页显示名（省名）
    QVector<CdnDnsIspServers> isps;    // 该地域各运营商的 DNS
};

// 预设地域列表：按华北/东北/华东/华中/华南/西南/西北列出 31 个省级行政区，
// 末尾附海外组。不再内置公共 DNS 清单；空 key（首次启动未选）回退到首项。
inline const QVector<CdnDnsRegion> &cdnDnsRegions()
{
    static const QVector<CdnDnsRegion> regions = {
        // ---------- 华北 ----------
        { QStringLiteral("beijing"), QStringLiteral("北京"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("219.141.136.10"), QStringLiteral("219.141.140.10") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("123.123.123.123"), QStringLiteral("202.106.0.20") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("221.130.33.60"), QStringLiteral("221.130.33.52") } } } },
        { QStringLiteral("tianjin"), QStringLiteral("天津"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("219.150.32.132"), QStringLiteral("219.146.0.132") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.99.104.68"), QStringLiteral("202.99.96.68") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.137.160.5"), QStringLiteral("211.137.160.185") } } } },
        { QStringLiteral("hebei"), QStringLiteral("河北"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("222.222.202.202"), QStringLiteral("222.222.222.222") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.99.160.68"), QStringLiteral("202.99.166.4") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.13.66"), QStringLiteral("211.138.19.68") } } } },
        { QStringLiteral("shanxi"), QStringLiteral("山西"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("59.49.49.49"), QStringLiteral("218.26.130.10") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.99.192.66"), QStringLiteral("202.99.192.68") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.106.2"), QStringLiteral("211.138.106.3") } } } },
        { QStringLiteral("neimenggu"), QStringLiteral("内蒙古"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("219.148.162.31"), QStringLiteral("222.74.39.50") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.99.224.68"), QStringLiteral("202.99.224.8") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.91.1"), QStringLiteral("211.138.91.2") } } } },

        // ---------- 东北 ----------
        { QStringLiteral("liaoning"), QStringLiteral("辽宁"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("219.148.204.66"), QStringLiteral("219.149.194.55") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.96.64.68"), QStringLiteral("202.96.69.38") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.137.32.178"), QStringLiteral("211.140.197.58") } } } },
        { QStringLiteral("jilin"), QStringLiteral("吉林"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("219.149.194.55"), QStringLiteral("219.149.194.56") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.98.0.68"), QStringLiteral("202.98.5.68") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.141.16.99"), QStringLiteral("211.141.0.99") } } } },
        { QStringLiteral("heilongjiang"), QStringLiteral("黑龙江"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("219.147.198.230"), QStringLiteral("219.147.198.242") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.97.224.68"), QStringLiteral("202.97.224.69") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.137.241.34"), QStringLiteral("211.137.241.35") } } } },

        // ---------- 华东 ----------
        { QStringLiteral("shanghai"), QStringLiteral("上海"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.96.209.133"), QStringLiteral("202.96.209.5") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("210.22.70.3"), QStringLiteral("210.22.84.3") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.136.112.50"), QStringLiteral("211.136.150.66") } } } },
        { QStringLiteral("jiangsu"), QStringLiteral("江苏"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("218.2.2.2"), QStringLiteral("218.4.4.4") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.6.4.66"), QStringLiteral("221.6.4.67") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("221.131.143.69"), QStringLiteral("112.4.0.55") } } } },
        { QStringLiteral("zhejiang"), QStringLiteral("浙江"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.101.172.35"), QStringLiteral("61.153.177.196") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.12.1.227"), QStringLiteral("221.12.33.227") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.140.13.188"), QStringLiteral("211.140.188.188") } } } },
        { QStringLiteral("anhui"), QStringLiteral("安徽"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("61.132.163.68"), QStringLiteral("202.102.213.68") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("218.104.78.2"), QStringLiteral("58.242.2.2") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.180.2"), QStringLiteral("211.138.180.3") } } } },
        { QStringLiteral("fujian"), QStringLiteral("福建"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("218.85.152.99"), QStringLiteral("218.85.157.99") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("218.104.128.106"), QStringLiteral("58.22.96.66") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.145.194"), QStringLiteral("211.138.151.161") } } } },
        { QStringLiteral("jiangxi"), QStringLiteral("江西"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.101.224.69"), QStringLiteral("202.101.226.68") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("220.248.192.12"), QStringLiteral("220.248.192.13") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.141.90.68"), QStringLiteral("211.141.90.69") } } } },
        { QStringLiteral("shandong"), QStringLiteral("山东"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("219.146.1.66"), QStringLiteral("219.147.1.66") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.102.128.68"), QStringLiteral("202.102.152.3") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("218.201.96.130"), QStringLiteral("211.137.191.26") } } } },

        // ---------- 华中 ----------
        { QStringLiteral("henan"), QStringLiteral("河南"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("222.88.88.88"), QStringLiteral("222.85.85.85") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("202.102.224.68"), QStringLiteral("202.102.227.68") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.24.66"), QStringLiteral("211.138.30.66") } } } },
        { QStringLiteral("hubei"), QStringLiteral("湖北"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.103.24.68"), QStringLiteral("202.103.0.68") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("218.104.111.114"), QStringLiteral("218.104.111.122") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.137.58.20"), QStringLiteral("211.137.64.163") } } } },
        { QStringLiteral("hunan"), QStringLiteral("湖南"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("222.246.129.80"), QStringLiteral("59.51.78.211") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("58.20.127.170"), QStringLiteral("58.20.127.238") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.142.210.98"), QStringLiteral("211.142.210.100") } } } },

        // ---------- 华南 ----------
        { QStringLiteral("guangdong"), QStringLiteral("广东"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.96.128.86"), QStringLiteral("202.96.128.166") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("210.21.196.6"), QStringLiteral("221.5.88.88") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.136.192.6"), QStringLiteral("211.139.163.6") } } } },
        { QStringLiteral("guangxi"), QStringLiteral("广西"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.103.225.68"), QStringLiteral("202.103.224.68") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.7.128.68"), QStringLiteral("221.7.136.68") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.245.180"), QStringLiteral("211.138.245.181") } } } },
        { QStringLiteral("hainan"), QStringLiteral("海南"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.100.192.68"), QStringLiteral("202.100.209.226") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("211.97.96.65"), QStringLiteral("221.11.132.2") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("221.176.88.95"), QStringLiteral("211.138.164.6") } } } },

        // ---------- 西南 ----------
        { QStringLiteral("chongqing"), QStringLiteral("重庆"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("61.128.192.68"), QStringLiteral("61.128.128.68") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.5.203.98"), QStringLiteral("221.5.203.86") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("218.201.4.3"), QStringLiteral("218.201.17.2") } } } },
        { QStringLiteral("sichuan"), QStringLiteral("四川"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("61.139.2.69"), QStringLiteral("218.6.200.139") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("119.6.6.6"), QStringLiteral("124.161.87.155") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.137.96.205"), QStringLiteral("211.137.82.4") } } } },
        { QStringLiteral("guizhou"), QStringLiteral("贵州"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.98.192.67"), QStringLiteral("202.98.198.167") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.13.28.234"), QStringLiteral("221.13.30.242") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.139.5.29"), QStringLiteral("211.139.5.30") } } } },
        { QStringLiteral("yunnan"), QStringLiteral("云南"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("222.172.200.68"), QStringLiteral("61.166.150.123") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.3.131.11"), QStringLiteral("221.3.131.12") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.139.29.68"), QStringLiteral("211.139.29.69") } } } },
        { QStringLiteral("xizang"), QStringLiteral("西藏"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.98.224.68"), QStringLiteral("202.98.224.69") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.13.65.34") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.139.73.34"), QStringLiteral("211.139.73.35") } } } },

        // ---------- 西北 ----------
        { QStringLiteral("shaanxi"), QStringLiteral("陕西"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("218.30.19.40"), QStringLiteral("61.134.1.4") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.11.1.67"), QStringLiteral("221.11.1.68") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.137.130.3"), QStringLiteral("211.137.130.19") } } } },
        { QStringLiteral("gansu"), QStringLiteral("甘肃"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.100.64.68"), QStringLiteral("61.178.0.93") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.7.34.10"), QStringLiteral("221.7.34.1") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("218.203.160.194"), QStringLiteral("218.203.160.195") } } } },
        { QStringLiteral("qinghai"), QStringLiteral("青海"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.100.128.68"), QStringLiteral("202.100.136.68") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.207.58.58"), QStringLiteral("221.207.58.68") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("211.138.75.123") } } } },
        { QStringLiteral("ningxia"), QStringLiteral("宁夏"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("202.100.0.68"), QStringLiteral("202.100.96.68") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.199.12.158"), QStringLiteral("211.93.0.81") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("218.203.123.116") } } } },
        { QStringLiteral("xinjiang"), QStringLiteral("新疆"), {
            { QStringLiteral("电信"), QStringList{ QStringLiteral("61.128.114.133"), QStringLiteral("61.128.114.134") } },
            { QStringLiteral("联通"), QStringList{ QStringLiteral("221.7.1.20"), QStringLiteral("221.7.1.21") } },
            { QStringLiteral("移动"), QStringList{ QStringLiteral("218.202.152.130"), QStringLiteral("218.202.152.131") } } } },

        // ---------- 海外 ----------
        { QStringLiteral("overseas"), QStringLiteral("海外"), {
            { QStringLiteral("海外"), QStringList{ QStringLiteral("8.8.8.8"), QStringLiteral("9.9.9.9") } } } },
    };
    return regions;
}

// 按 key 取该地域的运营商分组；空 key 回退到首项（北京），未知 key 返回空列表。
inline QVector<CdnDnsIspServers> dnsIspServersForRegion(const QString &key)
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

// 按 key 取该地域三家运营商的 DNS 服务器合并表（去重、保持顺序），
// 交给 DnsResolver 一起查询。空 key 回退到首项（北京），未知 key 返回空列表。
inline QStringList dnsServersForRegion(const QString &key)
{
    QStringList merged;
    for (const CdnDnsIspServers &group : dnsIspServersForRegion(key)) {
        for (const QString &server : group.servers) {
            if (!merged.contains(server)) {
                merged.append(server);
            }
        }
    }
    return merged;
}

// 从省级运营商 DNS 的 IPv4 地址派生同 /24 网段的代表客户端 IP：末段取 50
// （若原本就是 50 则取 51）。运营商 DNS 必然落在对应省、对应运营商的地址段内，
// 因此用它作为 HTTPDNS 的客户端 IP 参数可稳定触发该省该线路的 GSLB 调度，
// 无需额外维护 93 条客户端 IP，也不引入静态节点清单的时效性问题。
// 非法 IPv4 返回空串。
inline QString httpDnsClientIpForServer(const QString &server)
{
    const QStringList parts = server.split(QLatin1Char('.'));
    if (parts.size() != 4) {
        return {};
    }
    int values[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        const int v = parts.at(i).toInt(&ok);
        if (!ok || v < 0 || v > 255) {
            return {};
        }
        values[i] = v;
    }
    return QStringLiteral("%1.%2.%3.%4")
        .arg(values[0]).arg(values[1]).arg(values[2])
        .arg(values[3] == 50 ? 51 : 50);
}

// 按 key 取该地域电信/联通/移动三家运营商的代表客户端 IP（去重、保持顺序）。
// 海外组无省级运营商归属，返回空列表（由 cdnDnsQueryForRegion 回退 UDP）。
inline QStringList httpDnsClientIpsForRegion(const QString &key)
{
    QStringList merged;
    for (const CdnDnsIspServers &group : dnsIspServersForRegion(key)) {
        if (group.isp == QStringLiteral("海外")) {
            continue;
        }
        if (group.servers.isEmpty()) {
            continue;
        }
        const QString clientIp = httpDnsClientIpForServer(group.servers.first());
        if (!clientIp.isEmpty() && !merged.contains(clientIp)) {
            merged.append(clientIp);
        }
    }
    return merged;
}

// 按模式与地域构造一轮解析描述。空 mode 视为 httpdns；HTTPDNS 模式下若该地域
// 没有代表客户端 IP（海外组、未知 key），自动回退到 UDP 直连所配置的服务器。
inline CdnDnsQuery cdnDnsQueryForRegion(const QString &key, const QString &mode)
{
    CdnDnsQuery query;
    query.mode = mode.isEmpty() ? QString::fromLatin1(kCdnDnsModeHttpDns) : mode;
    query.servers = dnsServersForRegion(key);
    if (query.mode == QLatin1String(kCdnDnsModeHttpDns)) {
        query.clientIps = httpDnsClientIpsForRegion(key);
        if (query.clientIps.isEmpty()) {
            query.mode = QString::fromLatin1(kCdnDnsModeUdp);
        }
    }
    return query;
}

} // namespace net

#endif // NET_CONTRACTS_CDN_DNS_REGIONS_H
