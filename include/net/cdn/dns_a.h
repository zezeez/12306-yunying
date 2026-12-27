#ifndef NET_CDN_DNS_A_H
#define NET_CDN_DNS_A_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

#include <QtNetwork/QUdpSocket>

#include "core/flow/request_token.h"
#include "net/contracts/cdn_dns_regions.h"

class QTcpSocket;
class QTimer;

namespace core { class LogBus; }

namespace net {
namespace cdn {

// DNS 查询目标：CDN 调度只针对该主机；历史实现与之一致。
inline const char kDnsQueryHost[] = "kyfw.12306.cn";

// HTTPDNS 服务端（备选模式）：明文 HTTP 80，公开免鉴权接口，支持 ip 参数指定调度客户端。
inline const char kHttpDnsHost[] = "119.29.29.29";
inline constexpr quint16 kHttpDnsPort = 80;

// 纯函数：构造 HTTPDNS 查询请求（只接受 IPv4/IPv6 字符，防请求行注入）。
QByteArray buildHttpDnsRequest(const QString &clientIp);
// 纯函数：解析 HTTPDNS 响应正文里分号分隔的 IPv4 地址列表，去重且保持顺序。
// 自动剥离 HTTP 响应头；非法地址忽略。
QStringList parseHttpDnsAddresses(const QByteArray &body);
// 严格解析 HTTPDNS 响应：要求完整 2xx、支持 Content-Length 与 chunked，
// 不完整（eof 为连接正常结束且无长度信息时才算完整）或非 2xx 返回 false。
// 总响应长度由调用方限制在 kMaxHttpResponseBytes 以内。
bool parseHttpDnsResponse(const QByteArray &raw, bool eof, QStringList &addresses);

// EDNS0 建议 UDP 载荷（RFC 8467）；ECS 选项码（RFC 7871）。
inline constexpr quint16 kEcsUdpPayloadSize = 1232;
inline constexpr quint16 kEcsOptionCode = 8;

// 编译期开关：qmake 命令行加 DEFINES+=NET_CDN_DNS_IPV6 才启用 AAAA。
// 默认不开：buildAaaaQuery 返回空、parseAddressRecords 等价 parseARecords、
// DnsResolver 每条查询只发 A 记录，行为与 9.8 节初始实现一致。
#if defined(NET_CDN_DNS_IPV6)
inline constexpr int kCdnDnsQueriesPerServer = 2;
#else
inline constexpr int kCdnDnsQueriesPerServer = 1;
#endif

// 纯函数：构造一条标准地址查询报文（QDCOUNT=1，RD=1）。
// buildAQuery 的 QTYPE=A(1)，buildAaaaQuery 的 QTYPE=AAAA(28)
// （未定义 NET_CDN_DNS_IPV6 时后者恒返回空）。
// id 为 16 位事务号；host 为点分域名；ecsSubnet 为可选 IPv4 CIDR 代表网段
// （如 219.141.136.0/24），非空时在 Additional 段追加 EDNS0 OPT + ECS 选项；
// host 非法或 ecsSubnet 非法时返回空。
QByteArray buildAQuery(quint16 id, const QString &host,
                       const QString &ecsSubnet = QString());
QByteArray buildAaaaQuery(quint16 id, const QString &host,
                          const QString &ecsSubnet = QString());

// 纯函数：解析 DNS 应答报文里的地址记录，去重且保持出现顺序。
// parseARecords 只收 A（点分 IPv4），保留给既有调用与测试；
// parseAddressRecords 在开启 IPv6 时同时收 A 与 AAAA（RFC 5952 压缩格式），
// 关闭时与 parseARecords 等价。
// 只接受与 queryId / queryName / 期望 QTYPE 对应的应答（严格校验 Question 段），
// 做完整边界校验，任何越界或非法报文即停止并返回，绝不越界读取
// （评审二轮 DNS/TXT 边界要求的延伸）。
QStringList parseARecords(const QByteArray &packet, quint16 queryId,
                          const QString &queryName);
QStringList parseAddressRecords(const QByteArray &packet, quint16 queryId,
                                const QString &queryName);

// 地址记录查询器：网络线程持有，按 net::CdnDnsQuery 描述发起一轮查询，
// 汇总去重后一次性回调。支持两种模式：
//   - ecs（默认）：向 query.servers（119.29.29.29 / 223.5.5.5）的 UDP 53 为每个
//     代表网段发一条带 EDNS Client Subnet（RFC 7871）的查询报文；subnets 为空时
//     每服务器只发一条不带 ECS 的普通查询。
//   - httpdns（备选）：向 kHttpDnsHost:80 为每个代表客户端 IP 发一条 HTTP 查询，
//     由 HTTPDNS 服务端按该省市运营商实时调度 GSLB。
// 两种模式共享代次、硬超时、计数日志与收口逻辑。Querier 可注入以便单测注入
// 确定性 UDP 报文，不依赖真实网络。
//
// 契约：
//   - start() 先作废旧代次，旧回包（含迟到 datagram）一律丢弃；
//   - 每条查询一个随机事务号，回包按 id 绑定期望服务器/QTYPE 并校验来源
//     （servers:53）与 Question 段，杜绝伪造/串台且非法报文不消耗 pending；
//   - 全部查询应答/超时后一次性回调；cancel()/析构后不再回调；
//   - 查询与回调都在创建它的线程（网络线程）执行。
class DnsResolver : public QObject
{
    Q_OBJECT
public:
    using Result = std::function<void(const QStringList &addresses)>;
    // 注入缝：给定事务号、服务器、查询报文，异步把应答交给 done；
    // 测试回调用捕获的 id 绑定本轮查询，生产路径从报文头读 id。
    using Querier = std::function<void(quint16 id, const QString &server,
                                       const QByteArray &query,
                                       std::function<void(const QByteArray &)> done)>;

    explicit DnsResolver(core::LogBus *log = nullptr, Querier querier = {},
                         int timeoutMs = 3000, QObject *parent = nullptr);
    ~DnsResolver() override;

    // 发起一轮查询；重复调用作废旧轮。query 由调用方用
    // net::cdnDnsQueryForRegion(regionKey, mode) 换算；无目标时直接回调空结果。
    void start(Result done, const net::CdnDnsQuery &query = {});
    void cancel();

    // 单测专用：把 UDP 查询目标端口从 53 改到回环测试端口，便于本地 QUdpSocket
    // 验证来源地址/端口校验；生产路径始终使用 53。
    void setDnsPortForTest(quint16 port) { m_dnsPort = port; }
    // 单测专用：把 HTTPDNS 端点指向本地假 HTTP 服务，验证响应上限与完整性判定。
    void setHttpDnsEndpointForTest(const QString &host, quint16 port)
    {
        m_httpDnsHost = host;
        m_httpDnsPort = port;
    }

private:
    // 本轮某条查询的期望：事务号 → 目标服务器与 QTYPE，用于校验 UDP 回包来源与意图。
    struct ExpectedQuery {
        QString server;
        quint16 qtype = 0;
    };

    bool requireNetworkThread(const char *entry) const;
    void startUdp(const net::CdnDnsQuery &query, quint64 round);
    void startHttpDns(const QStringList &clientIps, quint64 round);
    void startTimeoutTimer(quint64 round);
    void cleanupHttpSockets();
    quint16 claimId();
    void finishOne(quint16 id, const QStringList &found, bool answered = true);
    void onReply(quint16 id, const QByteArray &packet);
    void onHttpReply(quint16 id, const QStringList &addresses, bool answered);
    void finalizeRound();

    core::LogBus *m_log = nullptr;
    Querier m_querier;
    int m_timeoutMs = 3000;
    core::flow::RoundToken m_round;
    bool m_active = false;
    int m_pending = 0;
    int m_queriesIssued = 0;        // 本轮发出的查询总数，用于收口日志区分「无应答」与「解析空」
    int m_failed = 0;               // 连接/响应失败数，计入「无应答」并在日志中单列
    QString m_mode;                 // 本轮解析模式，用于收口日志标识 ECS / HTTPDNS
    bool m_usedEcs = false;         // 本轮是否携带 ECS 选项，用于收口日志标识
    QList<quint16> m_ids;
    QHash<quint16, ExpectedQuery> m_expected; // 事务号 → 期望服务器与 QTYPE
    QStringList m_addresses;
    Result m_done;
    QUdpSocket *m_socket = nullptr; // UDP 路径的 socket（注入 querier 时不创建）
    QList<QTcpSocket *> m_httpSockets;              // HTTPDNS 路径的并发 TCP 连接
    QHash<QTcpSocket *, QByteArray> m_httpBuffers;  // 每个连接的响应缓冲
    QHash<QTcpSocket *, quint16> m_httpIds;         // 每个 HTTP DNS 连接的事务号
    // M-4：完整响应可能已收齐但对端不关连接（keep-alive / 忽略
    // Connection: close）。收口前先把这些连接增量解析出来，别当「无应答」丢掉。
    void collectCompletedHttpResponses();
    QTimer *m_timer = nullptr;      // 生产路径的硬超时定时器（成员化以便 cancel 时停止）
    quint64 m_roundToken = 0;       // 本轮代次：定时器回调据此丢弃旧轮次的迟到超时
    quint16 m_dnsPort = 53;         // UDP 查询/应答端口，仅在单测中注入改写
    QString m_httpDnsHost = QString::fromLatin1(kHttpDnsHost);
    quint16 m_httpDnsPort = kHttpDnsPort;
};

} // namespace cdn
} // namespace net

#endif // NET_CDN_DNS_A_H
