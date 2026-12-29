#include "net/cdn/dns_a.h"

#include "core/log/log_bus.h"
#include "net/common/protocolclient.h" // net::requireNetworkThread 共享守卫

#include <QHostAddress>
#include <QNetworkDatagram>
#include <QPointer>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>

#include <algorithm>

namespace net {
namespace cdn {
namespace {

constexpr quint16 kDnsPort = 53;
constexpr int kMaxPacketBytes = 4096; // 公用 UDP DNS 应答上限；超出即拒收
constexpr int kMaxHttpResponseBytes = 64 * 1024; // HTTPDNS 响应硬上限
constexpr quint16 kTypeA = 1;
constexpr quint16 kTypeAaaa = 28;
constexpr quint16 kClassIn = 1;
constexpr quint16 kTypeOpt = 41; // EDNS0 OPT 伪记录

// Qt6 在 Windows 双栈 socket 上会把 IPv4 回包的来源报成 ::ffff:a.b.c.d，
// 与 QHostAddress("a.b.c.d") 的 operator== 不等；规范化后再比对，避免误拒真实回包。
QHostAddress normalizeAddress(const QHostAddress &addr)
{
    if (addr.protocol() == QAbstractSocket::IPv6Protocol) {
        const Q_IPV6ADDR v6 = addr.toIPv6Address();
        bool mapped = true;
        for (int i = 0; i < 10; ++i) {
            if (v6[i] != 0) {
                mapped = false;
                break;
            }
        }
        if (mapped && v6[10] == 0xFF && v6[11] == 0xFF) {
            const quint32 ipv4 = (quint32(v6[12]) << 24) | (quint32(v6[13]) << 16)
                               | (quint32(v6[14]) << 8) | quint32(v6[15]);
            return QHostAddress(ipv4);
        }
    }
    return addr;
}

// 大端写入 16 位字段。
void put16(QByteArray &buf, quint16 v)
{
    buf.append(static_cast<char>((v >> 8) & 0xFF));
    buf.append(static_cast<char>(v & 0xFF));
}

// 大端读取：所有偏移访问都先校验剩余字节数，越界返回 false。
bool readU16(const QByteArray &buf, int offset, quint16 &out)
{
    if (offset < 0 || offset + 2 > buf.size()) {
        return false;
    }
    const auto *p = reinterpret_cast<const uchar *>(buf.constData());
    out = static_cast<quint16>((p[offset] << 8) | p[offset + 1]);
    return true;
}

// 跳过一段 DNS 域名（label 序列，0 结束，支持 0xC0 压缩指针）。
// 返回跳过的字节数；越界、label 超长、压缩指针环或跳到报文外返回 -1。
// 压缩指针最多跟 16 跳，防止恶意环导致死循环。
int skipName(const QByteArray &buf, int offset, int maxJumps = 16)
{
    int pos = offset;
    int jumps = 0;
    bool jumped = false;
    int bytesConsumed = 0;
    while (pos >= 0 && pos < buf.size()) {
        const uchar len = static_cast<uchar>(buf.at(pos));
        if ((len & 0xC0) == 0xC0) {
            if (pos + 1 >= buf.size()) {
                return -1;
            }
            const int pointer = ((len & 0x3F) << 8) | static_cast<uchar>(buf.at(pos + 1));
            if (pointer >= buf.size() || pointer >= offset || ++jumps > maxJumps) {
                // 指针不得指向报文外、不得回跳形成环（NXDOMAIN 构造常见手法）。
                return -1;
            }
            if (!jumped) {
                bytesConsumed = pos + 2 - offset;
                jumped = true;
            }
            pos = pointer;
            continue;
        }
        if (len & 0xC0) {
            return -1; // 保留位非法
        }
        pos += 1 + len;
        if (pos > buf.size()) {
            return -1;
        }
        if (!jumped) {
            bytesConsumed = pos - offset;
        }
        if (len == 0) {
            return bytesConsumed;
        }
    }
    return -1;
}

// 把点分域名编码成 DNS label 序列；单 label 超 63 字节或总长超 255 返回空。
QByteArray encodeName(const QString &host)
{
    const QByteArray ascii = host.toLower().toLatin1();
    if (ascii.isEmpty() || ascii.size() > 253) {
        return {};
    }
    QByteArray out;
    for (const QByteArray &label : ascii.split('.')) {
        if (label.isEmpty() || label.size() > 63) {
            return {};
        }
        out.append(static_cast<char>(label.size()));
        out.append(label);
    }
    out.append(static_cast<char>(0));
    return out;
}

// RFC 7871 EDNS Client Subnet 参数：IPv4 前缀长度与有效地址字节。
struct EcsSubnet {
    quint8 prefix = 0;
    QByteArray address;
};

// 严格解析 IPv4 CIDR（a.b.c.p/len，len 1..32）；主机位清零，仅保留前缀字节。
bool parseEcsSubnet(const QString &cidr, EcsSubnet &out)
{
    const QStringList parts = cidr.split(QLatin1Char('/'));
    if (parts.size() != 2) {
        return false;
    }
    bool ok = false;
    const int prefix = parts.at(1).toInt(&ok);
    if (!ok || prefix < 1 || prefix > 32) {
        return false;
    }
    const QStringList octets = parts.at(0).split(QLatin1Char('.'));
    if (octets.size() != 4) {
        return false;
    }
    QByteArray addr;
    addr.reserve(4);
    for (const QString &octet : octets) {
        if (octet.isEmpty() || octet.size() > 3) {
            return false;
        }
        bool numOk = false;
        const int v = octet.toInt(&numOk);
        if (!numOk || v < 0 || v > 255) {
            return false;
        }
        addr.append(static_cast<char>(v));
    }
    const int bytes = (prefix + 7) / 8;
    const int rem = prefix % 8;
    if (rem != 0) {
        addr[bytes - 1] =
            static_cast<char>(static_cast<uchar>(addr.at(bytes - 1)) & (0xFF << (8 - rem)));
    }
    out.prefix = static_cast<quint8>(prefix);
    out.address = addr.left(bytes);
    return true;
}

// 在查询报文末尾追加 EDNS0 OPT 伪记录与 ECS 选项（RFC 7871 §6），
// 并把 ARCOUNT 置 1。非法 CIDR 返回 false。
bool appendEcsOpt(QByteArray &packet, const QString &subnet)
{
    EcsSubnet ecs;
    if (!parseEcsSubnet(subnet, ecs)) {
        return false;
    }
    QByteArray option;
    put16(option, kEcsOptionCode); // OPTION-CODE = 8 (ECS)
    put16(option, static_cast<quint16>(4 + ecs.address.size()));
    put16(option, 1); // FAMILY = 1 (IPv4)
    option.append(static_cast<char>(ecs.prefix)); // SOURCE PREFIX-LENGTH
    option.append(static_cast<char>(0));          // SCOPE PREFIX-LENGTH = 0（客户端提示）
    option.append(ecs.address);

    // OPT RR：NAME=0（根标签 1 字节）, TYPE=41, CLASS=UDP 载荷上限,
    // TTL=扩展 RCODE/VERSION/DO, RDLENGTH
    packet.append(static_cast<char>(0));
    put16(packet, kTypeOpt);
    put16(packet, kEcsUdpPayloadSize);
    put16(packet, 0); // TTL 高 16 位
    put16(packet, 0); // TTL 低 16 位
    put16(packet, static_cast<quint16>(option.size()));
    packet.append(option);
    packet[10] = 0; // ARCOUNT 高 16 位
    packet[11] = 1; // ARCOUNT 低 16 位
    return true;
}

// 构造标准查询报文；A 与 AAAA 只差 QTYPE，ecsSubnet 非空时追加 ECS OPT。
QByteArray buildQuery(quint16 id, const QString &host, quint16 qtype,
                      const QString &ecsSubnet)
{
    const QByteArray name = encodeName(host);
    if (name.isEmpty()) {
        return {};
    }
    QByteArray packet;
    packet.reserve(12 + name.size() + 4 + 32);
    put16(packet, id);      // ID
    put16(packet, 0x0100);  // RD=1，标准查询
    put16(packet, 1);       // QDCOUNT
    put16(packet, 0);       // ANCOUNT
    put16(packet, 0);       // NSCOUNT
    put16(packet, 0);       // ARCOUNT（追加 OPT 后置 1）
    packet.append(name);
    put16(packet, qtype);   // QTYPE = A(1) 或 AAAA(28)
    put16(packet, kClassIn);
    if (!ecsSubnet.isEmpty() && !appendEcsOpt(packet, ecsSubnet)) {
        return {};
    }
    return packet;
}

#if defined(NET_CDN_DNS_IPV6)
// 16 字节 AAAA RDATA → RFC 5952 文本：小写十六进制、去掉前导零、
// 最长连续零段（长度 >= 2）压缩成 ::；调用方已保证 offset+16 不越界。
QString formatIpv6(const QByteArray &buf, int offset)
{
    quint16 words[8] = {};
    for (int i = 0; i < 8; ++i) {
        const int at = offset + i * 2;
        words[i] = static_cast<quint16>((static_cast<uchar>(buf.at(at)) << 8)
                                        | static_cast<uchar>(buf.at(at + 1)));
    }
    int bestStart = -1;
    int bestLen = 0;
    for (int i = 0; i < 8;) {
        if (words[i] != 0) {
            ++i;
            continue;
        }
        int j = i;
        while (j < 8 && words[j] == 0) {
            ++j;
        }
        if (j - i > bestLen) {
            bestStart = i;
            bestLen = j - i;
        }
        i = j;
    }
    if (bestLen < 2) {
        bestStart = -1; // 单段 0 不压缩，避免产出歧义写法
    }
    QString out;
    for (int i = 0; i < 8; ++i) {
        if (bestStart == i) {
            out += QStringLiteral("::");
            i += bestLen - 1;
            continue;
        }
        if (!out.isEmpty() && !out.endsWith(QLatin1Char(':'))) {
            out += QLatin1Char(':');
        }
        out += QString::number(words[i], 16);
    }
    return out;
}
#endif // NET_CDN_DNS_IPV6

} // namespace

QByteArray buildAQuery(quint16 id, const QString &host, const QString &ecsSubnet)
{
    return buildQuery(id, host, kTypeA, ecsSubnet);
}

QByteArray buildAaaaQuery(quint16 id, const QString &host, const QString &ecsSubnet)
{
#if defined(NET_CDN_DNS_IPV6)
    return buildQuery(id, host, kTypeAaaa, ecsSubnet);
#else
    Q_UNUSED(id)
    Q_UNUSED(host)
    Q_UNUSED(ecsSubnet)
    return {};
#endif
}

namespace {

uchar asciiLower(uchar c)
{
    return (c >= 'A' && c <= 'Z') ? static_cast<uchar>(c - 'A' + 'a') : c;
}

// 校验 Question 段：QNAME 必须与期望查询一致（忽略 ASCII 大小写、禁止压缩指针），
// QCLASS=IN，QTYPE 匹配期望类型；pos 推进到 Answer 段起始。
bool checkQuestion(const QByteArray &packet, int &pos, const QString &queryName,
                   int expectedQType, bool includeAaaa)
{
    const QByteArray expectedName = encodeName(queryName);
    if (expectedName.isEmpty() || pos + expectedName.size() + 4 > packet.size()) {
        return false;
    }
    for (int i = 0; i < expectedName.size(); ++i) {
        if (asciiLower(static_cast<uchar>(packet.at(pos + i)))
            != static_cast<uchar>(expectedName.at(i))) {
            return false;
        }
    }
    pos += expectedName.size();
    quint16 qtype = 0, qclass = 0;
    if (!readU16(packet, pos, qtype) || !readU16(packet, pos + 2, qclass)
        || qclass != kClassIn) {
        return false;
    }
    const bool typeOk = expectedQType > 0
        ? (qtype == expectedQType)
        : (qtype == kTypeA || (includeAaaa && qtype == kTypeAaaa));
    if (!typeOk) {
        return false;
    }
    pos += 4; // QTYPE + QCLASS
    return true;
}

// A-only 与 A/AAAA 两种口径共用同一套边界校验；includeAaaa 决定是否收 AAAA。
// expectedQType > 0 时要求 Question 的 QTYPE 与之精确一致（生产路径按事务号绑定）。
// valid 输出报文结构是否合法：非法报文不得消耗 pending；合法 NODATA 应答 valid=true。
QStringList parseRecords(const QByteArray &packet, quint16 queryId,
                         const QString &queryName, bool includeAaaa,
                         int expectedQType, bool *valid)
{
#if !defined(NET_CDN_DNS_IPV6)
    Q_UNUSED(includeAaaa)
#endif
    if (valid != nullptr) {
        *valid = false;
    }
    QStringList result;
    if (packet.isEmpty() || packet.size() > kMaxPacketBytes) {
        return result;
    }
    quint16 id = 0;
    if (!readU16(packet, 0, id) || id != queryId) {
        return result; // 事务号不匹配：不是本轮这条查询的回包
    }
    if (packet.size() < 4) {
        return result;
    }
    const uchar flagsHi = static_cast<uchar>(packet.at(2));
    const uchar flagsLo = static_cast<uchar>(packet.at(3));
    if ((flagsHi & 0x80) == 0) {
        return result; // QR=0，不是应答
    }
    // L-9：TC=1 表示应答被截断（>1232 字节或开了 IPv6 更容易触发）。
    // 截断应答不能当完整应答使用，否则节点静默变少/为空；此处判为非法，
    // 由上层按「无有效应答」处理（重试走 TCP 是更大的改动）。
    if (flagsHi & 0x02) {
        return result;
    }

    quint16 qdcount = 0, ancount = 0;
    if (!readU16(packet, 4, qdcount) || !readU16(packet, 6, ancount)) {
        return result;
    }
    if (qdcount != 1) {
        return result; // 标准应答只回显本轮那一条 Question
    }

    // 严格校验 Question 的 QNAME/QTYPE/QCLASS，防止伪造或串台答案进入节点列表。
    int pos = 12;
    if (!checkQuestion(packet, pos, queryName, expectedQType, includeAaaa)) {
        return result;
    }

    // L-10：RCODE 非 0（NXDOMAIN/SERVFAIL/REFUSED）是「合法但无结果」的应答：
    // 消费掉这条查询并计为失败，不再拖满整轮 3s 超时、也不记成「无应答」。
    // 只有结构非法/QR=0/Question 不符才不消费。
    if (flagsLo & 0x0F) {
        if (valid != nullptr) {
            *valid = true;
        }
        return result;
    }

    // 解析 Answer 段：只收 CLASS=IN 且 RDLENGTH 与类型匹配的 A/AAAA，
    // 忽略 Authority/Additional 段（含服务器回显的 OPT 记录）。
    for (quint16 i = 0; i < ancount; ++i) {
        const int nameSkipped = skipName(packet, pos);
        if (nameSkipped < 0) {
            return result;
        }
        pos += nameSkipped;
        quint16 type = 0, clazz = 0, rdlength = 0;
        // RR 布局：TYPE(2) CLASS(2) TTL(4) RDLENGTH(2) RDATA。
        // RDLENGTH 在 pos+8，不能把 TTL 高 16 位当成长度。
        if (!readU16(packet, pos, type) || !readU16(packet, pos + 2, clazz)
            || !readU16(packet, pos + 8, rdlength)) {
            return result;
        }
        pos += 10;
        if (pos + rdlength > packet.size()) {
            return result;
        }
        // L-13：A 分支同样受期望 QTYPE 门控：AAAA 查询不应接受 A 记录。
        const bool wantA = expectedQType == kTypeA || expectedQType == 0;
        if (clazz == kClassIn && wantA && type == kTypeA && rdlength == 4) {
            const QString addr = QStringLiteral("%1.%2.%3.%4")
                                     .arg(static_cast<uchar>(packet.at(pos)))
                                     .arg(static_cast<uchar>(packet.at(pos + 1)))
                                     .arg(static_cast<uchar>(packet.at(pos + 2)))
                                     .arg(static_cast<uchar>(packet.at(pos + 3)));
            if (!result.contains(addr)) {
                result.append(addr);
            }
#if defined(NET_CDN_DNS_IPV6)
        } else if (includeAaaa && clazz == kClassIn && type == kTypeAaaa
                   && rdlength == 16) {
            const QString addr = formatIpv6(packet, pos);
            if (!result.contains(addr)) {
                result.append(addr);
            }
#endif
        }
        pos += rdlength;
    }
    if (valid != nullptr) {
        *valid = true;
    }
    return result;
}

} // namespace

QStringList parseARecords(const QByteArray &packet, quint16 queryId,
                          const QString &queryName)
{
    return parseRecords(packet, queryId, queryName, false, kTypeA, nullptr);
}

QStringList parseAddressRecords(const QByteArray &packet, quint16 queryId,
                                const QString &queryName)
{
#if defined(NET_CDN_DNS_IPV6)
    return parseRecords(packet, queryId, queryName, true, 0, nullptr);
#else
    return parseARecords(packet, queryId, queryName);
#endif
}

DnsResolver::DnsResolver(core::LogBus *log, Querier querier, int timeoutMs, QObject *parent)
    : QObject(parent)
    , m_log(log)
    , m_querier(std::move(querier))
    , m_timeoutMs(timeoutMs > 0 ? timeoutMs : 3000)
    , m_httpDnsPort(kHttpDnsPort)
{
}

DnsResolver::~DnsResolver()
{
    cancel();
}

bool DnsResolver::requireNetworkThread(const char *entry) const
{
    if (net::isOnNetworkThread(this)) {
        return true;
    }
    // 跨线程调用只记日志并拒绝；DnsResolver 允许注入空 log（单测路径），
    // 因此不能直接用只接受 LogBus& 的 requireNetworkThread()。
    if (m_log != nullptr) {
        m_log->post(QStringLiteral("DnsResolver 入口 %1 被跨线程调用，已拒绝")
                        .arg(QString::fromLatin1(entry)));
    }
    return false;
}

void DnsResolver::start(Result done, const net::CdnDnsQuery &query)
{
    if (!requireNetworkThread("start")) {
        return;
    }
    cancel();
    m_done = std::move(done);
    m_active = true;
    m_queriesIssued = 0;
    m_failed = 0;
    m_mode = query.mode;
    m_usedEcs = !query.subnets.isEmpty();
    const quint64 round = m_round.begin();
    m_ids.clear();
    m_expected.clear();
    m_addresses.clear();
    if (query.mode == QLatin1String(kCdnDnsModeHttpDns) && !query.clientIps.isEmpty()) {
        startHttpDns(query.clientIps, round);
        return;
    }
    startUdp(query, round);
}

void DnsResolver::startUdp(const net::CdnDnsQuery &query, quint64 round)
{
    if (query.servers.isEmpty()) {
        finalizeRound();
        return;
    }
    // 每个服务器 × 每个 ECS 代表网段各发一条查询；subnets 为空时每服务器
    // 只发一条不带 ECS 的普通查询。
    const QStringList subnets =
        query.subnets.isEmpty() ? QStringList{ QString() } : query.subnets;
    const int totalQueries = query.servers.size() * subnets.size()
                             * kCdnDnsQueriesPerServer;
    m_ids.reserve(totalQueries);
    const QString host = QString::fromLatin1(kDnsQueryHost);

    const QPointer<DnsResolver> self(this);
    if (m_querier) {
        // 注入路径：每条查询一个事务号（开 IPv6 后两个），按 id 匹配回包。
        m_pending = totalQueries;
        for (const QString &server : query.servers) {
            for (const QString &subnet : subnets) {
                // 先领完本条查询所有号再发查询：即便注入的 querier 同步回调，
                // 也不会让 AAAA 查询复用已被移除的 A 事务号。
                const quint16 idA = claimId();
                m_expected.insert(idA, ExpectedQuery{ server, kTypeA });
#if defined(NET_CDN_DNS_IPV6)
                const quint16 idAaaa = claimId();
                m_expected.insert(idAaaa, ExpectedQuery{ server, kTypeAaaa });
#endif
                const QByteArray queryA = buildAQuery(idA, host, subnet);
#if defined(NET_CDN_DNS_IPV6)
                const QByteArray queryAaaa = buildAaaaQuery(idAaaa, host, subnet);
#endif
                m_querier(idA, server, queryA,
                          [self, idA](const QByteArray &packet) {
                              if (self) {
                                  self->onReply(idA, packet);
                              }
                          });
#if defined(NET_CDN_DNS_IPV6)
                m_querier(idAaaa, server, queryAaaa,
                          [self, idAaaa](const QByteArray &packet) {
                              if (self) {
                                  self->onReply(idAaaa, packet);
                              }
                          });
#endif
            }
        }
        if (m_pending == 0) {
            finalizeRound();
        }
        return;
    }

    // 生产路径：一个 UDP socket 汇总；开 IPv6 后同一 socket 也发 AAAA 查询。
    if (m_socket != nullptr) {
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    m_socket = new QUdpSocket(this);
    m_pending = totalQueries;
    for (const QString &server : query.servers) {
        const QHostAddress address(server);
        for (const QString &subnet : subnets) {
            const quint16 idA = claimId();
            m_expected.insert(idA, ExpectedQuery{ server, kTypeA });
#if defined(NET_CDN_DNS_IPV6)
            const quint16 idAaaa = claimId();
            m_expected.insert(idAaaa, ExpectedQuery{ server, kTypeAaaa });
#endif
            const QByteArray queryA = buildAQuery(idA, host, subnet);
#if defined(NET_CDN_DNS_IPV6)
            const QByteArray queryAaaa = buildAaaaQuery(idAaaa, host, subnet);
#endif
            if (queryA.isEmpty() || address.isNull()) {
                --m_pending;
                m_expected.remove(idA);
            } else {
                // L-11：发送失败（断网/无路由/缓冲满）必须按发送失败收口，
                // 不能留在期望表里干等硬超时、被记成「无应答、失败 0」。
                const qint64 sent = m_socket->writeDatagram(queryA, address, m_dnsPort);
                if (sent != queryA.size()) {
                    --m_pending;
                    m_expected.remove(idA);
                    // C5：从 m_ids 一并移除，避免 finalizeRound 把它同时算进
                    // "无应答"与"发送失败"，导致 answered 为负。
                    m_ids.removeAll(idA);
                    ++m_failed;
                }
            }
#if defined(NET_CDN_DNS_IPV6)
            if (queryAaaa.isEmpty() || address.isNull()) {
                --m_pending;
                m_expected.remove(idAaaa);
            } else {
                const qint64 sent = m_socket->writeDatagram(queryAaaa, address, m_dnsPort);
                if (sent != queryAaaa.size()) {
                    --m_pending;
                    m_expected.remove(idAaaa);
                    m_ids.removeAll(idAaaa);
                    ++m_failed;
                }
            }
#endif
        }
    }
    // 生产路径 readyRead：只接受来自本轮 servers:m_dnsPort、事务号已登记、
    // 且 Question 与期望查询一致的应答；伪造/垃圾报文不得消耗 pending。
    // 最后一条有效应答会在 onReply() 里触发 finalizeRound()，把 m_socket
    // abort()/deleteLater() 后置为 nullptr。用局部 QPointer 持有本轮 socket +
    // 逐轮校验代次/活动状态：
    //   - QPointer 不随成员置空而悬空，对象被真正删除时自动置空；
    //   - 代次校验保证 onReply 收口后立刻退出，旧 socket 残留数据不会串到新一轮。
    QObject::connect(m_socket, &QUdpSocket::readyRead, this, [self, round]() {
        if (!self || !self->m_active || !self->m_round.isCurrent(round)) {
            return;
        }
        const QPointer<QUdpSocket> socket = self->m_socket;
        while (socket && self->m_active && self->m_round.isCurrent(round)
               && socket->hasPendingDatagrams()) {
            const QNetworkDatagram datagram = socket->receiveDatagram();
            const QHostAddress sender = datagram.senderAddress();
            quint16 id = 0;
            if (sender.isNull() || datagram.senderPort() != self->m_dnsPort
                || !readU16(datagram.data(), 0, id)) {
                continue;
            }
            const auto expected = self->m_expected.constFind(id);
            if (expected == self->m_expected.cend()
                || normalizeAddress(QHostAddress(expected->server))
                       != normalizeAddress(sender)) {
                continue; // 来源或事务号不属于本轮查询：不得消耗 pending
            }
            self->onReply(id, datagram.data());
        }
    });

    if (m_pending == 0) {
        finalizeRound();
        return;
    }
    startTimeoutTimer(round);
}

void DnsResolver::startHttpDns(const QStringList &clientIps, quint64 round)
{
    const QPointer<DnsResolver> self(this);
    m_pending = clientIps.size();
    for (int i = 0; i < clientIps.size(); ++i) {
        const quint16 id = claimId();
        const QByteArray request = buildHttpDnsRequest(clientIps.at(i));
        if (request.isEmpty()) {
            --m_pending;
            continue;
        }
        QTcpSocket *socket = new QTcpSocket(this);
        m_httpSockets.append(socket);
        m_httpBuffers.insert(socket, QByteArray());
        m_httpIds.insert(socket, id);
        QObject::connect(socket, &QTcpSocket::readyRead, this, [self, socket, id, round]() {
            if (!self || !self->m_active || !self->m_round.isCurrent(round)) {
                return;
            }
            auto it = self->m_httpBuffers.find(socket);
            if (it == self->m_httpBuffers.end()) {
                return;
            }
            *it += socket->readAll();
            if (it->size() > kMaxHttpResponseBytes) {
                // 超过 64 KiB 直接中止并记为失败，防止超时前无限增长。
                self->m_httpBuffers.remove(socket);
                self->m_httpIds.remove(socket);
                self->onHttpReply(id, QStringList(), false);
                socket->abort();
                return;
            }
            // M-4：增量解析。完整响应（Content-Length 收齐或 chunked 终止块）
            // 已经到达就不必等对端 FIN——keep-alive 或忽略 Connection: close 的
            // 服务端会让旧实现一直等到硬超时，把已收齐的地址全部丢掉。
            QStringList addresses;
            if (parseHttpDnsResponse(*it, false, addresses)) {
                self->m_httpBuffers.remove(socket);
                self->m_httpIds.remove(socket);
                self->onHttpReply(id, addresses, true);
                socket->disconnectFromHost();
            }
        });
        // 同一条连接的断开与出错都可能触发：onHttpReply 用事务号去重保证幂等。
        // 按「完整 2xx 响应」而非信号类型判定成功。正常 FIN 也会触发
        // RemoteHostClosedError，故按 eof 处理；连接拒绝/重置等计为失败，
        // 不得消耗为「应答」而让收口日志与诊断语义相反。
        const auto finish = [self, socket, id, round](bool eof, bool hadError) {
            if (!self || !self->m_active || !self->m_round.isCurrent(round)) {
                return;
            }
            if (eof && !hadError) {
                // FIN 与最后一段数据可能在同一事件循环批次到达：收口前再读一次，
                // 避免 buffer 尚空就把完整响应误判为连接失败。
                auto it = self->m_httpBuffers.find(socket);
                if (it != self->m_httpBuffers.end()) {
                    *it += socket->readAll();
                    if (it->size() > kMaxHttpResponseBytes) {
                        self->m_httpBuffers.remove(socket);
                        self->onHttpReply(id, QStringList(), false);
                        socket->abort();
                        return;
                    }
                }
            }
            const QByteArray raw = self->m_httpBuffers.take(socket);
            self->m_httpIds.remove(socket);
            QStringList addresses;
            const bool ok = !hadError && parseHttpDnsResponse(raw, eof, addresses);
            self->onHttpReply(id, addresses, ok);
        };
        QObject::connect(socket, &QTcpSocket::disconnected, this, [finish]() {
            finish(true, false);
        });
        QObject::connect(socket, &QTcpSocket::errorOccurred, this, [finish, socket]() {
            const bool remoteClosed =
                socket->error() == QAbstractSocket::RemoteHostClosedError;
            finish(remoteClosed, !remoteClosed);
        });
        socket->connectToHost(QHostAddress(m_httpDnsHost), m_httpDnsPort);
        socket->write(request);
    }
    if (m_pending <= 0) {
        finalizeRound();
        return;
    }
    startTimeoutTimer(round);
}

void DnsResolver::startTimeoutTimer(quint64 round)
{
    // 硬超时：到点就用已收集到的结果收口，不让慢服务器拖住网络线程。
    // 定时器成员化：cancel()/新一轮 start() 会先停掉它，避免旧轮次的迟到超时
    // 终结新轮次；回调再用代次校验兜一层（同一事件循环里 deleteLater 尚未生效时）。
    if (m_timer != nullptr) {
        m_timer->stop();
        m_timer->deleteLater();
    }
    const QPointer<DnsResolver> self(this);
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(m_timeoutMs);
    QObject::connect(m_timer, &QTimer::timeout, this, [self, round]() {
        if (self && self->m_round.isCurrent(round) && self->m_active) {
            // M-4：超时收口前先把已收齐的完整响应解析出来，别记成「无应答」。
            self->collectCompletedHttpResponses();
            self->finalizeRound();
        }
    });
    m_timer->start();
}

void DnsResolver::cleanupHttpSockets()
{
    for (QTcpSocket *socket : m_httpSockets) {
        QObject::disconnect(socket, nullptr, nullptr, nullptr);
        socket->abort();
        socket->deleteLater();
    }
    m_httpSockets.clear();
    m_httpBuffers.clear();
    m_httpIds.clear();
}

void DnsResolver::collectCompletedHttpResponses()
{
    // 对端不关连接时，完整响应可能已经在缓冲里：超时收口前逐个解析，
    // 能解析出来的立即按「已应答」收口（finishOne 按事务号幂等）。
    const QList<QTcpSocket *> sockets = m_httpBuffers.keys();
    for (QTcpSocket *socket : sockets) {
        auto it = m_httpBuffers.find(socket);
        if (it == m_httpBuffers.end()) {
            continue;
        }
        QStringList addresses;
        if (!parseHttpDnsResponse(it.value(), false, addresses)) {
            continue;
        }
        const quint16 id = m_httpIds.value(socket, 0);
        m_httpBuffers.erase(it);
        m_httpIds.remove(socket);
        if (id != 0) {
            onHttpReply(id, addresses, true);
        }
    }
}

quint16 DnsResolver::claimId()
{
    // 事务号不可预测：不再由轮次计数器派生（首轮 2、后续 4、6…），
    // 改用密码学安全随机源；同轮内仍须互异，避免回绕撞号。
    quint16 id = 0;
    do {
        // L-12：用系统级随机源（global() 是 MT19937，事务号可预测性偏高）。
        id = static_cast<quint16>(QRandomGenerator::system()->bounded(0x10000));
    } while (m_ids.contains(id));
    m_ids.append(id);
    ++m_queriesIssued; // 每条实际发出的查询计一发，收口日志据此区分「无应答/解析空」
    return id;
}

void DnsResolver::finishOne(quint16 id, const QStringList &found, bool answered)
{
    if (!m_active || m_ids.removeAll(id) == 0) {
        return;
    }
    m_expected.remove(id);
    if (!answered) {
        ++m_failed;
    }
    for (const QString &address : found) {
        if (!m_addresses.contains(address)) {
            m_addresses.append(address);
        }
    }
    --m_pending;
    if (m_pending <= 0) {
        finalizeRound();
    }
}

void DnsResolver::onHttpReply(quint16 id, const QStringList &addresses, bool answered)
{
    finishOne(id, addresses, answered);
}

void DnsResolver::onReply(quint16 id, const QByteArray &packet)
{
    if (!m_active) {
        return;
    }
    // 事务号必须来自本轮 claimId() 的期望表；非法或已消解的报文不得解析、
    // 更不得消耗 pending（此前生产路径从报文前两字节读 id 导致校验恒真）。
    const auto expected = m_expected.constFind(id);
    if (expected == m_expected.cend()) {
        return;
    }
    bool valid = false;
    const QStringList found = parseRecords(packet, id, QString::fromLatin1(kDnsQueryHost),
                                           expected->qtype == kTypeAaaa,
                                           expected->qtype, &valid);
    if (!valid) {
        return; // Question/Answer 校验失败：忽略，等真实回包或超时收口
    }
    // 每条查询的事务号只计一次：同一 id 的重复 datagram（重传/环路）不得重复
    // 累加地址、也不得重复递减 m_pending。finishOne 用 removeAll 做幂等收口。
    finishOne(id, found);
}

void DnsResolver::finalizeRound()
{
    if (!m_active) {
        return;
    }
    m_active = false;
    // 收口前先算清计数：m_ids 里剩的是超时未收口的查询，m_failed 是明确
    // 连接/响应失败的查询，二者共同计入「无应答」；发出数 - 无应答数 = 有效应答数。
    // 用于把「0 条地址」区分成「查询不可达/失败」与「有应答但无 A/AAAA 记录」。
    const int unanswered = m_ids.size() + m_failed;
    const int answered = m_queriesIssued - unanswered;
    m_ids.clear();
    m_expected.clear();
    // 提前收口时停掉硬超时定时器，避免稍后超时回调再触发一次（代次校验也会挡）。
    if (m_timer != nullptr) {
        m_timer->stop();
        m_timer->deleteLater();
        m_timer = nullptr;
    }
    if (m_socket != nullptr) {
        QObject::disconnect(m_socket, nullptr, nullptr, nullptr);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    cleanupHttpSockets();
    Result done = std::move(m_done);
    m_done = {};
    QStringList addresses = m_addresses;
    m_addresses.clear();
    if (m_log != nullptr) {
        const QString modeTag = m_mode == QLatin1String(kCdnDnsModeHttpDns)
            ? QStringLiteral("HTTPDNS")
            : (m_usedEcs ? QStringLiteral("ECS") : QStringLiteral("UDP"));
        m_log->post(QStringLiteral("CDN DNS 解析（%1）%2：发出 %3 条查询，应答 %4 / 无应答 %5，得到 %6 条地址记录（A/AAAA，失败 %7）")
                        .arg(modeTag, QString::fromLatin1(kDnsQueryHost))
                        .arg(m_queriesIssued).arg(answered).arg(unanswered)
                        .arg(addresses.size()).arg(m_failed));
    }
    if (done) {
        done(addresses);
    }
}

void DnsResolver::cancel()
{
    m_round.invalidate();
    m_active = false;
    m_pending = 0;
    m_ids.clear();
    m_expected.clear();
    m_addresses.clear();
    m_done = {};
    // 取消也要停掉硬超时定时器，否则它会带着旧代次继续存活直到触发。
    if (m_timer != nullptr) {
        m_timer->stop();
        m_timer->deleteLater();
        m_timer = nullptr;
    }
    if (m_socket != nullptr) {
        QObject::disconnect(m_socket, nullptr, nullptr, nullptr);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    cleanupHttpSockets();
}

QByteArray buildHttpDnsRequest(const QString &clientIp)
{
    if (clientIp.isEmpty()) {
        return {};
    }
    for (QChar c : clientIp) {
        if (!c.isDigit() && c != QLatin1Char('.') && c != QLatin1Char(':')) {
            return {};
        }
    }
    return QByteArray("GET /d?dn=") + QByteArray(kDnsQueryHost)
           + QByteArray("&ip=") + clientIp.toUtf8()
           + QByteArray(" HTTP/1.1\r\nHost: ") + QByteArray(kHttpDnsHost)
           + QByteArray("\r\nConnection: close\r\n\r\n");
}

// 从 HTTPDNS 正文里提取分号分隔的 IPv4 地址，去重且保持顺序。
QStringList extractIpv4Addresses(const QByteArray &payload)
{
    QStringList addresses;
    const QString text = QString::fromUtf8(payload).trimmed();
    for (const QString &token : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const QString ip = token.trimmed();
        if (ip.isEmpty()) {
            continue;
        }
        const QHostAddress addr(ip);
        if (addr.isNull() || addr.protocol() != QAbstractSocket::IPv4Protocol) {
            continue;
        }
        if (!addresses.contains(ip)) {
            addresses.append(ip);
        }
    }
    return addresses;
}

bool parseHttpDnsResponse(const QByteArray &raw, bool eof, QStringList &addresses)
{
    addresses.clear();
    const int headerEnd = raw.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        return false; // 响应头未收齐
    }
    const int lineEnd = raw.indexOf("\r\n");
    // L-15：状态行 CRLF 与「空行 CRLF」紧邻（服务端一个头都不给）时
    // lineEnd == headerEnd 是合法的 close-delimited 2xx，不能判成非法。
    if (lineEnd < 0 || lineEnd > headerEnd) {
        return false;
    }
    const QByteArray status = raw.left(lineEnd);
    if (!status.startsWith("HTTP/1.0 ") && !status.startsWith("HTTP/1.1 ")) {
        return false;
    }
    const QList<QByteArray> parts = status.split(' ');
    bool statusOk = false;
    const int code = parts.size() >= 2 ? parts.at(1).toInt(&statusOk) : 0;
    if (!statusOk || code < 200 || code > 299) {
        return false; // 非 2xx（含代理错误页）不得当作有效应答
    }

    qint64 contentLength = -1;
    bool chunked = false;
    const QByteArray headers = raw.mid(lineEnd + 2, headerEnd - (lineEnd + 2));
    for (const QByteArray &line : headers.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        const int colon = trimmed.indexOf(':');
        if (colon < 0) {
            continue;
        }
        const QByteArray key = trimmed.left(colon).trimmed().toLower();
        const QByteArray value = trimmed.mid(colon + 1).trimmed();
        if (key == "content-length") {
            bool lengthOk = false;
            const qlonglong parsed = value.toLongLong(&lengthOk);
            if (!lengthOk || parsed < 0 || parsed > kMaxHttpResponseBytes) {
                return false;
            }
            // L-14：重复的 Content-Length 取值冲突时必须失败（否则可能被
            // 按错误长度截断）；取值一致可接受。
            if (contentLength >= 0 && contentLength != parsed) {
                return false;
            }
            contentLength = parsed;
        } else if (key == "transfer-encoding") {
            if (value.toLower().contains("chunked")) {
                chunked = true;
            }
        }
    }

    // L-14：Content-Length 与 Transfer-Encoding 同时出现属畸形（长度歧义），
    // 一律拒绝，避免按错误长度截断响应。
    if (contentLength >= 0 && chunked) {
        return false;
    }

    const QByteArray rawPayload = raw.mid(headerEnd + 4);
    if (chunked) {
        QByteArray decoded;
        int pos = 0;
        while (true) {
            const int crlf = rawPayload.indexOf("\r\n", pos);
            if (crlf < 0) {
                return false;
            }
            const QByteArray sizeToken =
                rawPayload.mid(pos, crlf - pos).split(';').first().trimmed();
            bool sizeOk = false;
            const qint64 chunkSize = sizeToken.toLongLong(&sizeOk, 16);
            if (!sizeOk || chunkSize < 0) {
                return false;
            }
            pos = crlf + 2;
            if (chunkSize == 0) {
                // L-14：终止块之后是 trailer 段，必须以空行结束才算完整；
                // 只找一个 CRLF 会把未收齐的 trailer 当成成功。
                int trailerPos = pos;
                while (true) {
                    const int trailerLineEnd = rawPayload.indexOf("\r\n", trailerPos);
                    if (trailerLineEnd < 0) {
                        return false; // trailer 未收齐
                    }
                    if (trailerLineEnd == trailerPos) {
                        break; // 空行：trailer 段结束
                    }
                    trailerPos = trailerLineEnd + 2;
                }
                addresses = extractIpv4Addresses(decoded);
                return true;
            }
            if (chunkSize > kMaxHttpResponseBytes - decoded.size()
                || pos + chunkSize + 2 > rawPayload.size()) {
                return false;
            }
            decoded.append(rawPayload.constData() + pos, static_cast<int>(chunkSize));
            if (rawPayload.at(pos + chunkSize) != '\r'
                || rawPayload.at(pos + chunkSize + 1) != '\n') {
                return false;
            }
            pos += static_cast<int>(chunkSize) + 2;
        }
    }
    if (contentLength >= 0) {
        if (rawPayload.size() < contentLength) {
            return false; // 声明长度未收齐
        }
        addresses = extractIpv4Addresses(rawPayload.left(static_cast<int>(contentLength)));
        return true;
    }
    // 无长度信息时，只有连接正常结束才能确认正文完整。
    if (!eof) {
        return false;
    }
    addresses = extractIpv4Addresses(rawPayload);
    return true;
}

QStringList parseHttpDnsAddresses(const QByteArray &body)
{
    QStringList addresses;
    return parseHttpDnsResponse(body, true, addresses) ? addresses : QStringList();
}

} // namespace cdn
} // namespace net
