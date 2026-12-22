#ifndef NET_CDN_DNS_A_H
#define NET_CDN_DNS_A_H

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

#include <QtNetwork/QUdpSocket>

#include "core/flow/request_token.h"

class QTimer;

namespace core { class LogBus; }

namespace net {
namespace cdn {

// DNS 查询目标：CDN 调度只针对该主机；历史实现与之一致。
inline const char kDnsQueryHost[] = "kyfw.12306.cn";

// 编译期开关：qmake 命令行加 DEFINES+=NET_CDN_DNS_IPV6 才启用 AAAA。
// 默认不开：buildAaaaQuery 返回空、parseAddressRecords 等价 parseARecords、
// DnsResolver 每台服务器只发 A 查询，行为与 9.8 节初始实现一致。
#if defined(NET_CDN_DNS_IPV6)
inline constexpr int kCdnDnsQueriesPerServer = 2;
#else
inline constexpr int kCdnDnsQueriesPerServer = 1;
#endif

// 公共 DNS 服务器清单（历史实现原样保留）。向每台都发一次 A 查询；
// 定义 NET_CDN_DNS_IPV6 时再各发一次 AAAA，汇总 IPv4 + IPv6。
// 单台失败不影响其它台。
inline const QStringList &dnsServers()
{
    static const QStringList servers = {
        QStringLiteral("1.2.4.8"),
        QStringLiteral("8.8.8.8"),
        QStringLiteral("114.114.114.114"),
        QStringLiteral("223.6.6.6"),
        QStringLiteral("4.2.2.1"),
        QStringLiteral("61.132.163.68"),
        QStringLiteral("221.130.33.60"),
        QStringLiteral("203.133.1.6"),
        QStringLiteral("119.29.29.29"),
        QStringLiteral("202.101.224.69"),
        QStringLiteral("114.114.115.115"),
        QStringLiteral("210.2.4.8"),
    };
    return servers;
}

// 纯函数：构造一条标准地址查询报文（QDCOUNT=1，RD=1）。
// buildAQuery 的 QTYPE=A(1)，buildAaaaQuery 的 QTYPE=AAAA(28)
// （未定义 NET_CDN_DNS_IPV6 时后者恒返回空）。
// id 为 16 位事务号；host 为点分域名。返回空表示 host 非法。
QByteArray buildAQuery(quint16 id, const QString &host);
QByteArray buildAaaaQuery(quint16 id, const QString &host);

// 纯函数：解析 DNS 应答报文里的地址记录，去重且保持出现顺序。
// parseARecords 只收 A（点分 IPv4），保留给既有调用与测试；
// parseAddressRecords 在开启 IPv6 时同时收 A 与 AAAA（RFC 5952 压缩格式），
// 关闭时与 parseARecords 等价。
// 只接受与 queryId / queryName 对应的应答；做完整边界校验，任何越界即停止
// 并返回已收集到的合法记录，绝不越界读取（评审二轮 DNS/TXT 边界要求的延伸）。
QStringList parseARecords(const QByteArray &packet, quint16 queryId,
                          const QString &queryName);
QStringList parseAddressRecords(const QByteArray &packet, quint16 queryId,
                                const QString &queryName);

// 地址记录查询器：网络线程持有，向 dnsServers() 里的每台服务器发 A 查询；
// 定义 NET_CDN_DNS_IPV6 时再各发一条 AAAA，汇总去重后回调。Querier 可注入
// 以便单测注入确定性报文，不依赖真实网络。
//
// 契约：
//   - start() 先作废旧代次，旧回包（含迟到 datagram）一律丢弃；
//   - 每类查询每服务器一个事务号（默认 N 个，开 IPv6 后 2N 个），
//     回包按 id 与事务号匹配，杜绝串台；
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

    // 发起一轮查询；重复调用作废旧轮。strategy 仅用于日志与测试标注。
    void start(Result done);
    void cancel();

private:
    bool requireNetworkThread(const char *entry) const;
    void onReply(int serverIndex, quint16 id, const QByteArray &packet);
    void finalizeRound();

    core::LogBus *m_log = nullptr;
    Querier m_querier;
    int m_timeoutMs = 3000;
    core::flow::RoundToken m_round;
    bool m_active = false;
    int m_pending = 0;
    QList<quint16> m_ids;
    QStringList m_addresses;
    Result m_done;
    QUdpSocket *m_socket = nullptr; // 生产路径的 UDP socket（注入 querier 时不创建）
    QTimer *m_timer = nullptr;      // 生产路径的硬超时定时器（成员化以便 cancel 时停止）
    quint64 m_roundToken = 0;       // 本轮代次：定时器回调据此丢弃旧轮次的迟到超时
};

} // namespace cdn
} // namespace net

#endif // NET_CDN_DNS_A_H
