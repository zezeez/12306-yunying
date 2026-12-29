#include "net/stun/stunclient.h"
#include "net/common/protocolclient.h" // net::requireNetworkThread 共享守卫

#include <QHostInfo>
#include <QRandomGenerator>
#include <QTimer>
#include <QUdpSocket>
#include <QThread>

#include <utility>

namespace net {
namespace {

// 单次尝试的超时与重试：公共 STUN 通常几十毫秒回包，1.2 秒足以覆盖弱网。
// 每台服务器最多试 2 个解析地址、每个地址最多 2 次；小米的 UDP 会间歇丢包，
// 靠多台服务器 + 多 A 记录兜底，而不是把单台超时拉长。
constexpr int kTimeoutMs = 1200;
constexpr int kMaxAttemptsPerAddress = 2;
constexpr int kMaxAddressesPerServer = 2;

// 整次 fetch 的硬预算：即使清单里每台都超时，也不能拖住支付状态机太久。
constexpr qint64 kTotalBudgetMs = 4000;

} // namespace

StunClient::StunClient(core::LogBus &log, QObject *parent, ServerList servers)
    : QObject(parent)
    , m_log(log)
    , m_servers(std::move(servers))
{
}

StunClient::StunClient(core::LogBus &log, QObject *parent, QString serverHost, quint16 serverPort)
    : StunClient(log, parent, ServerList{ stun::ServerSpec{ std::move(serverHost), serverPort } })
{
}

StunClient::~StunClient()
{
    // 析构只清资源，不回调：此时调用方可能已在销毁中。
    abort();
}

bool StunClient::requireNetworkThread(const char *entry) const
{
    // StunClient 由 NetworkStack 在网络线程构造并持有，命令入口必须同线程。
    // 复用 net 域唯一的守卫实现（与 ProtocolClient 同一套日志格式）。
    return net::requireNetworkThread(this, entry, "StunClient", m_log);
}

void StunClient::fetch(FetchCallback callback)
{
    if (!requireNetworkThread("fetch")) {
        return;
    }
    abort(); // 上一轮未完成的请求先作废，回调不会串到本轮

    m_callback = std::move(callback);
    m_pending = true;
    // 最近成功的服务器轮到队首：国内网络下能拿到应答的服务器下次优先命中，
    // 不必再从头把解析失败的域名逐个试一遍。
    if (!m_lastGoodHost.isEmpty() && m_servers.size() > 1) {
        for (int i = 1; i < m_servers.size(); ++i) {
            if (m_servers.at(i).host == m_lastGoodHost) {
                std::swap(m_servers[0], m_servers[i]);
                break;
            }
        }
    }
    m_serverIndex = 0;
    m_addressIndex = 0;
    m_addresses.clear();
    m_attempt = 0;
    ++m_generation;
    m_budget.start();

    // 统一硬截止：覆盖 DNS、握手与等待全部阶段。DNS 阶段是异步 lookupHost，
    // 若不单独起定时器，域名解析卡住时 startServer/startQuery/onTimeout 的
    // elapsed 检查都等不到执行，预算形同虚设。
    if (!m_deadlineTimer) {
        m_deadlineTimer = new QTimer(this);
        m_deadlineTimer->setSingleShot(true);
        connect(m_deadlineTimer, &QTimer::timeout, this, &StunClient::onDeadline);
    }
    m_deadlineTimer->start(kTotalBudgetMs);

    if (m_servers.isEmpty()) {
        m_log.post(QStringLiteral("STUN 查询失败：服务器清单为空"));
        finish(QString());
        return;
    }
    startServer();
}

void StunClient::startServer()
{
    if (!m_pending) {
        return;
    }
    if (m_budget.elapsed() >= kTotalBudgetMs) {
        m_log.post(QStringLiteral("STUN 查询超时（总预算 %1 ms）").arg(kTotalBudgetMs));
        finish(QString());
        return;
    }
    if (m_serverIndex >= m_servers.size()) {
        m_log.post(QStringLiteral("STUN 查询失败：%1 台服务器均无有效应答").arg(m_servers.size()));
        finish(QString());
        return;
    }

    // DNS 用异步解析，避免阻塞网络线程（QHostInfo::fromName 是同步阻塞的）。
    // 带上 generation：期间 abort/fetch 作废本轮请求后，迟到的解析回调不得继续。
    const quint64 generation = m_generation;
    QHostInfo::lookupHost(m_servers.at(m_serverIndex).host, this,
                          [this, generation](const QHostInfo &info) {
                              if (generation == m_generation && m_pending) {
                                  onResolved(info);
                              }
                          });
}

void StunClient::onResolved(const QHostInfo &info)
{
    if (!m_pending || m_serverIndex >= m_servers.size()) {
        return;
    }

    // IPv4 优先：映射出的公网 IPv4 更适合支付侧记录；IPv6 作为次选。
    QList<QHostAddress> addresses;
    const QList<QHostAddress> resolved = info.addresses();
    for (const QHostAddress &address : resolved) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol) {
            addresses.append(address);
        }
    }
    for (const QHostAddress &address : resolved) {
        if (address.protocol() != QAbstractSocket::IPv4Protocol) {
            addresses.append(address);
        }
    }

    if (addresses.isEmpty()) {
        m_log.post(QStringLiteral("STUN DNS 解析失败: %1").arg(info.errorString()));
        // 清空当前地址后 nextAddress() 会直接切到下一台服务器。
        m_addresses.clear();
        m_addressIndex = 0;
        nextAddress();
        return;
    }

    m_addresses = addresses.mid(0, kMaxAddressesPerServer);
    m_addressIndex = 0;
    m_serverPort = m_servers.at(m_serverIndex).port;
    startAddress();
}

void StunClient::startAddress()
{
    if (!m_pending || m_addressIndex >= m_addresses.size()) {
        return;
    }
    // 换地址可能也换了协议族（IPv4/IPv6），先 close 让 startQuery 按族重绑。
    closeSocket();
    m_serverAddress = m_addresses.at(m_addressIndex);
    m_attempt = 0;
    startQuery(m_serverAddress);
}

bool StunClient::startQuery(const QHostAddress &server)
{
    if (!m_socket) {
        m_socket = new QUdpSocket(this);
        connect(m_socket, &QUdpSocket::readyRead, this, &StunClient::onReadyRead);
    }

    // abort()/finish()/startAddress() 会 close socket；重新使用时必须重新绑定，
    // 否则 writeDatagram 隐式绑定到双栈地址，又踩上 ::ffff: sender 比较的坑。
    if (m_socket->state() != QAbstractSocket::BoundState) {
        // Windows 上未显式绑定的 QUdpSocket 是双栈：IPv4 回包的 sender 会呈现
        // 为 ::ffff:1.2.3.4，与纯 IPv4 的 server 用 == 比较不等，会把正常回包
        // 当成"别人的包"丢弃。按协议族显式绑定消除该歧义。
        const QHostAddress bindAddress =
            (server.protocol() == QAbstractSocket::IPv6Protocol)
                ? QHostAddress(QHostAddress::AnyIPv6)
                : QHostAddress(QHostAddress::AnyIPv4);
        if (!m_socket->bind(bindAddress, 0)) {
            m_log.post(QStringLiteral("STUN UDP 绑定失败: %1").arg(m_socket->errorString()));
            nextAddress();
            return false;
        }
    }

    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setSingleShot(true);
        connect(m_timer, &QTimer::timeout, this, &StunClient::onTimeout);
    }

    const qint64 remaining = kTotalBudgetMs - m_budget.elapsed();
    if (remaining <= 0) {
        m_log.post(QStringLiteral("STUN 查询超时（总预算 %1 ms）").arg(kTotalBudgetMs));
        finish(QString());
        return false;
    }

    // 每次尝试换一个 transaction id，避免"上次迟到的回包被这次当成有效应答"。
    m_txid.resize(12);
    QRandomGenerator *rng = QRandomGenerator::global();
    for (int i = 0; i < 12; ++i) {
        m_txid[i] = static_cast<char>(rng->bounded(256));
    }
    const QByteArray request = stun::buildBindingRequest(m_txid);

    const qint64 sent = m_socket->writeDatagram(request, server, m_serverPort);
    if (sent != request.size()) {
        m_log.post(QStringLiteral("STUN 发送失败: %1").arg(m_socket->errorString()));
        nextAddress();
        return false;
    }
    // 最后一次尝试不能越过总预算。
    m_timer->start(qMin<qint64>(kTimeoutMs, remaining));
    return true;
}

void StunClient::onReadyRead()
{
    if (!m_pending || !m_socket) {
        return;
    }
    // 延迟到事件循环空闲再停定时器：当前 readyRead 处理完可能还有同批报文。
    while (m_socket->hasPendingDatagrams()) {
        const qint64 pendingSize = m_socket->pendingDatagramSize();
        QByteArray buffer(static_cast<int>(pendingSize), Qt::Uninitialized);
        QHostAddress sender;
        quint16 senderPort = 0;
        const qint64 n = m_socket->readDatagram(buffer.data(), buffer.size(), &sender, &senderPort);
        if (n <= 0) {
            continue;
        }
        // isEqual 默认容忍 IPv4-mapped IPv6（::ffff:x.x.x.x）与纯 IPv4 等价。
        const bool fromServer =
            (senderPort == m_serverPort) && sender.isEqual(m_serverAddress);
        if (!fromServer) {
            continue;
        }

        const stun::ParsedResponse parsed = stun::parseResponse(buffer, m_txid);
        if (parsed.ok) {
            const QString ip = parsed.address.toString();
            m_log.post(QStringLiteral("STUN 查询成功: %1:%2 -> %3")
                           .arg(m_servers.at(m_serverIndex).host)
                           .arg(m_serverPort)
                           .arg(ip));
            // 记住成功的服务器：下次 fetch 优先用它，跳过前面解析失败的域名。
            m_lastGoodHost = m_servers.at(m_serverIndex).host;
            finish(ip);
            return;
        }
    }
}

void StunClient::onTimeout()
{
    if (!m_pending) {
        return;
    }
    if (m_budget.elapsed() >= kTotalBudgetMs) {
        m_log.post(QStringLiteral("STUN 查询超时（总预算 %1 ms）").arg(kTotalBudgetMs));
        finish(QString());
        return;
    }
    ++m_attempt;
    if (m_attempt < kMaxAttemptsPerAddress) {
        // 同一地址重试，socket 已绑定，无需重新解析 DNS。
        startQuery(m_serverAddress);
        return;
    }
    nextAddress();
}

void StunClient::nextAddress()
{
    if (!m_pending) {
        return;
    }
    ++m_addressIndex;
    if (m_addressIndex < m_addresses.size()) {
        startAddress();
        return;
    }
    // 当前服务器所有地址都失败，切下一台。
    ++m_serverIndex;
    m_attempt = 0;
    startServer();
}

void StunClient::onDeadline()
{
    if (!m_pending) {
        return;
    }
    // 统一截止时间到点：无论当前卡在 DNS、握手还是等待，立即收口。
    m_log.post(QStringLiteral("STUN 查询超时（总预算 %1 ms，统一截止）").arg(kTotalBudgetMs));
    finish(QString());
}

void StunClient::finish(const QString &ip)
{
    if (!m_pending) {
        return;
    }
    m_pending = false;
    if (m_timer) {
        m_timer->stop();
    }
    if (m_deadlineTimer) {
        m_deadlineTimer->stop();
    }
    closeSocket();
    FetchCallback callback = std::move(m_callback);
    m_callback = nullptr;
    if (callback) {
        callback(ip);
    }
}

bool StunClient::isPending() const
{
    if (!requireNetworkThread("isPending")) {
        return false;
    }
    return m_pending;
}

void StunClient::abort()
{
    if (!requireNetworkThread("abort")) {
        return;
    }
    ++m_generation; // 让在途 DNS 回调失效
    if (m_timer) {
        m_timer->stop();
    }
    if (m_deadlineTimer) {
        m_deadlineTimer->stop();
    }
    closeSocket();
    if (!m_pending) {
        return;
    }
    m_pending = false;
    m_callback = nullptr; // 取消后不再回调
}

void StunClient::closeSocket()
{
    if (m_socket) {
        m_socket->close();
    }
}

} // namespace net
