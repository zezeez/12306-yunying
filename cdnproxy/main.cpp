#include "net/cdn/cdnproxy.h"

#include <QCoreApplication>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <cstdio>

namespace {

// F20：CONNECT 头超过 8 KiB 直接拒绝。判定基于 "\r\n\r\n" 的位置，
// 而不是整个 pending 大小，避免已建立隧道后正常的请求体被误杀。
constexpr int kMaxHeaderBytes = 8192;
constexpr int kMaxPendingPayloadBytes = 64 * 1024; // M-07：连接阶段后续字节上限
constexpr int kConnectTimeoutMs = 2000;

struct Tunnel
{
    enum class State {
        ReadingHeader,
        Connecting,
        Connected,
        Rejected
    };
    QTcpSocket *client = nullptr;
    QTcpSocket *upstream = nullptr;
    QByteArray pending;
    int nextIndex = 0;
    State state = State::ReadingHeader;
    // F20：并行探测所有候选地址；首个连上的胜出，其余立即撤销。
    QHash<QTcpSocket *, int> attempts;
};

// 只做透明 CONNECT 隧道：不解密、不缓存、不改 Host/SNI。命中目标域名后按
// 用户提供的 IP 顺序轮换，某个 IP 连不上就试下一个。
class ConnectProxy : public QObject
{
public:
    explicit ConnectProxy(QObject *parent = nullptr)
        : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this, &ConnectProxy::onNewConnection);
    }

    bool start(quint16 port, const QStringList &addresses)
    {
        m_addresses = addresses;
        if (m_server.isListening()) {
            m_server.close();
        }
        if (!m_server.listen(QHostAddress::LocalHost, port)) {
            std::printf("cdnproxy: listen failed: %s\n",
                        qPrintable(m_server.errorString()));
            std::fflush(stdout);
            return false;
        }
        // R2-P1-07：listen 真正成功后才输出就绪握手。Controller 解析到它才
        // 把 runtime 置 enabled，避免 started 早于 listen 时连接被拒。
        std::printf("%s %u\n", net::cdn::kReadyToken,
                    static_cast<unsigned>(m_server.serverPort()));
        std::fflush(stdout);
        return true;
    }

private:
    void onNewConnection()
    {
        QTcpSocket *client = m_server.nextPendingConnection();
        auto *tunnel = new Tunnel;
        tunnel->client = client;
        m_tunnels.insert(client, tunnel);

        connect(client, &QTcpSocket::readyRead, this, [this, tunnel]() {
            onClientReadyRead(tunnel);
        });
        connect(client, &QTcpSocket::disconnected, this, [this, tunnel]() {
            cleanup(tunnel);
        });
        connect(client, &QTcpSocket::errorOccurred, this, [this, tunnel]() {
            cleanup(tunnel);
        });
    }

    void onClientReadyRead(Tunnel *tunnel)
    {
        if (!m_tunnels.contains(tunnel->client)) {
            return;
        }
        if (tunnel->state == Tunnel::State::Connected) {
            tunnel->upstream->write(tunnel->client->readAll());
            return;
        }
        if (tunnel->state == Tunnel::State::Rejected) {
            tunnel->client->readAll(); // 已拒绝，丢弃后续字节
            return;
        }

        tunnel->pending.append(tunnel->client->readAll());
        if (tunnel->state == Tunnel::State::ReadingHeader) {
            const int headerEnd = static_cast<int>(tunnel->pending.indexOf("\r\n\r\n"));
            // F20：无论头是否完整，先按头的实际长度限流；头未结束时也不能无限攒。
            const int headerBytes = headerEnd < 0 ? tunnel->pending.size() : headerEnd + 4;
            if (headerBytes > kMaxHeaderBytes) {
                reject(tunnel, "HTTP/1.1 431 Request Header Fields Too Large\r\n\r\n");
                return;
            }
            if (headerEnd < 0) {
                return;
            }

            QByteArray firstLine = tunnel->pending.left(static_cast<int>(tunnel->pending.indexOf('\n')));
            if (firstLine.endsWith('\r')) {
                firstLine.chop(1);
            }
            const QList<QByteArray> parts = firstLine.split(' ');
            const QString authority = parts.size() >= 2
                ? QString::fromLatin1(parts.at(1))
                : QString();
            const QString expected = QLatin1String(net::cdn::kTargetHost) + QLatin1Char(':')
                + QString::number(net::cdn::kTargetPort);
            if (parts.isEmpty() || parts.at(0) != "CONNECT"
                || authority.compare(expected, Qt::CaseInsensitive) != 0) {
                reject(tunnel, "HTTP/1.1 403 Forbidden\r\n\r\n");
                return;
            }

            // 头只解析一次：余下字节全部视为隧道 payload，连接阶段不得重入建连。
            tunnel->pending.remove(0, headerEnd + 4);
            tunnel->state = Tunnel::State::Connecting;
            connectUpstream(tunnel);
            return;
        }

        // Connecting：只缓存头之后的 payload，并设上限防止资源放大。
        if (tunnel->pending.size() > kMaxPendingPayloadBytes) {
            reject(tunnel, "HTTP/1.1 413 Payload Too Large\r\n\r\n");
        }
    }

    // F20：并行、非阻塞地连接所有候选地址。旧实现逐地址 waitForConnected(2s)
    // 会阻塞整个代理事件循环；N 个坏地址串行等待最长 2N 秒。
    // M-07：连接阶段已有在途尝试时禁止重入，否则额外 readyRead 会成倍建连。
    void connectUpstream(Tunnel *tunnel)
    {
        if (tunnel->state != Tunnel::State::Connecting || tunnel->upstream != nullptr
            || !tunnel->attempts.isEmpty()) {
            return;
        }
        if (m_addresses.isEmpty()) {
            reject(tunnel, "HTTP/1.1 502 Bad Gateway\r\n\r\n");
            return;
        }
        for (int offset = 0; offset < m_addresses.size(); ++offset) {
            const int index = (tunnel->nextIndex + offset) % m_addresses.size();
            auto *socket = new QTcpSocket(this);
            tunnel->attempts.insert(socket, index);
            // 以 socket 自身为 context：撤销/析构后回调自动失效，不需要 QPointer。
            connect(socket, &QTcpSocket::connected, socket, [this, tunnel, socket, index]() {
                acceptUpstream(tunnel, socket, index);
            });
            connect(socket, &QTcpSocket::errorOccurred, socket, [this, tunnel, socket]() {
                dropAttempt(tunnel, socket, true);
            });
            QTimer::singleShot(kConnectTimeoutMs, socket, [this, tunnel, socket]() {
                dropAttempt(tunnel, socket, true);
            });
            socket->connectToHost(m_addresses.at(index), net::cdn::kTargetPort);
        }
    }

    void dropAttempt(Tunnel *tunnel, QTcpSocket *socket, bool rejectWhenAllFail)
    {
        if (!tunnel->attempts.contains(socket)) {
            return;
        }
        tunnel->attempts.remove(socket);
        socket->disconnect();
        socket->abort();
        socket->deleteLater();
        if (rejectWhenAllFail && tunnel->upstream == nullptr && tunnel->attempts.isEmpty()
            && m_tunnels.contains(tunnel->client)) {
            reject(tunnel, "HTTP/1.1 502 Bad Gateway\r\n\r\n");
        }
    }

    void acceptUpstream(Tunnel *tunnel, QTcpSocket *socket, int index)
    {
        if (!tunnel->attempts.contains(socket) || tunnel->upstream != nullptr
            || !m_tunnels.contains(tunnel->client)) {
            dropAttempt(tunnel, socket, false);
            return;
        }
        // 胜出者保留，其余候选一律撤销，避免后续回包互相抢写。
        const QList<QTcpSocket *> others = tunnel->attempts.keys();
        for (QTcpSocket *other : others) {
            if (other != socket) {
                dropAttempt(tunnel, other, false);
            }
        }
        tunnel->attempts.remove(socket);
        tunnel->upstream = socket;
        tunnel->state = Tunnel::State::Connected;
        tunnel->nextIndex = (index + 1) % m_addresses.size();

        tunnel->client->write("HTTP/1.1 200 Connection Established\r\n"
                              "Proxy-Agent: yunying-cdn-proxy\r\n\r\n");
        connect(socket, &QTcpSocket::readyRead, socket, [this, tunnel]() {
            if (m_tunnels.contains(tunnel->client)) {
                tunnel->client->write(tunnel->upstream->readAll());
            }
        });
        connect(socket, &QTcpSocket::disconnected, socket, [this, tunnel]() {
            if (m_tunnels.contains(tunnel->client)) {
                tunnel->client->disconnectFromHost();
            }
        });
        connect(socket, &QTcpSocket::errorOccurred, socket, [this, tunnel]() {
            cleanup(tunnel);
        });

        // 头已在上一步从 pending 中移除，余下全是 payload。
        const QByteArray rest = tunnel->pending;
        tunnel->pending.clear();
        if (!rest.isEmpty()) {
            socket->write(rest);
        }
    }

    // M-07：拒绝后立即摘除隧道并撤销全部候选，防止后续 readyRead 重入。
    void reject(Tunnel *tunnel, const QByteArray &response)
    {
        if (!m_tunnels.contains(tunnel->client)) {
            return;
        }
        tunnel->state = Tunnel::State::Rejected;
        m_tunnels.remove(tunnel->client);
        const QList<QTcpSocket *> attempts = tunnel->attempts.keys();
        for (QTcpSocket *socket : attempts) {
            socket->disconnect();
            socket->abort();
            socket->deleteLater();
        }
        tunnel->attempts.clear();
        QTcpSocket *client = tunnel->client;
        client->disconnect();
        client->write(response);
        client->flush();
        client->disconnectFromHost();
        client->deleteLater();
        tunnel->client = nullptr;
        delete tunnel;
    }

    void cleanup(Tunnel *tunnel)
    {
        if (tunnel == nullptr || !m_tunnels.contains(tunnel->client)) {
            return;
        }
        m_tunnels.remove(tunnel->client);
        // F20：撤销所有未胜出的连接尝试；它们仍可能稍后 connected。
        const QList<QTcpSocket *> attempts = tunnel->attempts.keys();
        for (QTcpSocket *socket : attempts) {
            socket->disconnect();
            socket->abort();
            socket->deleteLater();
        }
        tunnel->attempts.clear();
        if (tunnel->upstream != nullptr) {
            tunnel->upstream->disconnect();
            tunnel->upstream->abort();
            tunnel->upstream->deleteLater();
        }
        if (tunnel->client != nullptr) {
            tunnel->client->disconnect();
            tunnel->client->abort();
            tunnel->client->deleteLater();
        }
        delete tunnel;
    }

    QTcpServer m_server;
    QStringList m_addresses;
    QHash<QTcpSocket *, Tunnel *> m_tunnels;
};

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    quint16 port = net::cdn::kDefaultProxyPort;
    QStringList addresses;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--port") && i + 1 < argc) {
            bool ok = false;
            const int parsed = QString::fromLocal8Bit(argv[++i]).toInt(&ok);
            if (ok && parsed >= 1 && parsed <= 65535) {
                port = static_cast<quint16>(parsed);
            }
            continue;
        }
        QHostAddress address;
        if (address.setAddress(arg) && !address.isNull() && !address.isLoopback()
            && !address.isMulticast() && !address.isBroadcast()) {
            addresses.append(address.toString());
        }
    }
    if (addresses.isEmpty()) {
        std::printf("cdnproxy: no usable IP address supplied\n");
        return 2;
    }

    ConnectProxy proxy;
    if (!proxy.start(port, addresses)) {
        return 3;
    }
    return app.exec();
}
