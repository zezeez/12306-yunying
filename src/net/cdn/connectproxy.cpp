#include "net/cdn/connectproxy.h"

#include "net/cdn/cdnproxy.h"

#include <QAbstractSocket>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QTcpServer>
#include <QTcpSocket>

#include <memory>

namespace net::cdn {

namespace {

// F20：CONNECT 头超过 8 KiB 直接拒绝。判定基于 "\r\n\r\n" 的位置，
// 而不是整个 pending 大小，避免已建立隧道后正常的请求体被误杀。
constexpr int kMaxHeaderBytes = 8192;
// M-07：连接阶段后续字节上限
constexpr int kMaxPendingPayloadBytes = 64 * 1024;
constexpr int kConnectTimeoutMs = 2000;

struct Tunnel
{
    enum class State {
        ReadingHeader,
        Connecting,
        Connected,
        Closing,   // 对端正常关闭后的收尾阶段：写缓冲排空即结束
        Rejected
    };
    QPointer<QTcpSocket> client;
    QPointer<QTcpSocket> upstream;
    QByteArray pending;
    int nextIndex = 0;
    State state = State::ReadingHeader;
    // F20：并行探测所有候选地址；首个连上的胜出，其余立即撤销。
    QHash<QTcpSocket *, int> attempts;
    // 关闭序列：两端各自半关闭后才收尾，任一方向都不再丢数据（H-1）。
    bool clientClosed = false;    // 客户端已半关闭（FIN）
    bool upstreamClosed = false;  // 上游已关闭（FIN）
};

} // namespace

class ConnectProxy::Impl : public QObject
{
public:
    explicit Impl(ConnectProxy *owner) : QObject(owner), m_owner(owner) {}

    bool start(quint16 port, const QStringList &addresses, quint16 targetPort)
    {
        m_addresses = addresses;
        m_targetPort = targetPort != 0 ? targetPort : kTargetPort;
        connect(&m_server, &QTcpServer::newConnection, this, &Impl::onNewConnection);
        if (!m_server.listen(QHostAddress::LocalHost, port)) {
            emit m_owner->listenFailed(m_server.errorString());
            return false;
        }
        return true;
    }

    void stop()
    {
        m_server.close();
        const QList<std::shared_ptr<Tunnel>> tunnels = m_tunnels.values();
        m_tunnels.clear();
        for (const std::shared_ptr<Tunnel> &tunnel : tunnels) {
            if (!tunnel->client.isNull()) {
                tunnel->client.data()->disconnect();
                tunnel->client.data()->abort();
                tunnel->client.data()->deleteLater();
            }
            if (!tunnel->upstream.isNull()) {
                tunnel->upstream.data()->disconnect();
                tunnel->upstream.data()->abort();
                tunnel->upstream.data()->deleteLater();
            }
        }
    }

    quint16 serverPort() const { return m_server.serverPort(); }

    // 热更新：地址列表立即生效（后续新隧道使用新列表）；端口变化时重新监听。
    quint16 applyConfig(quint16 port, const QStringList &addresses)
    {
        m_addresses = addresses;
        const quint16 current = m_server.serverPort();
        if (port == 0 || port == current) {
            return current;
        }
        m_server.close();
        if (!m_server.listen(QHostAddress::LocalHost, port)) {
            emit m_owner->listenFailed(m_server.errorString());
            return 0;
        }
        return m_server.serverPort();
    }

private:
    void onNewConnection()
    {
        QTcpSocket *client = m_server.nextPendingConnection();
        auto tunnel = std::make_shared<Tunnel>();
        tunnel->client = client;
        m_tunnels.insert(client, tunnel);

        connect(client, &QTcpSocket::readyRead, this, [this, tunnel]() {
            onClientReadyRead(tunnel);
        });
        connect(client, &QTcpSocket::disconnected, this, [this, tunnel]() {
            finishClient(tunnel);
        });
        connect(client, &QTcpSocket::errorOccurred, this,
                [this, tunnel](QAbstractSocket::SocketError error) {
                    // H-1：FIN（对端正常关闭）不是错误，走优雅收尾而不是 abort。
                    if (error == QAbstractSocket::RemoteHostClosedError) {
                        finishClient(tunnel);
                        return;
                    }
                        cleanup(tunnel, true);
                });
    }

    void onClientReadyRead(const std::shared_ptr<Tunnel> &tunnel)
    {
        if (tunnel->state == Tunnel::State::Rejected || tunnel->client.isNull()) {
            return;
        }
        QTcpSocket *client = tunnel->client.data();
        if (tunnel->state == Tunnel::State::ReadingHeader) {
            tunnel->pending.append(client->readAll());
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

            const QByteArray firstLine = tunnel->pending.left(static_cast<int>(tunnel->pending.indexOf('\n')));
            const QList<QByteArray> parts = firstLine.split(' ');
            const QString authority = parts.size() >= 2
                ? QString::fromLatin1(parts.at(1))
                : QString();
            const QString expected = QLatin1String(kTargetHost) + QLatin1Char(':')
                + QString::number(m_targetPort);
            if (parts.isEmpty() || parts.at(0) != "CONNECT"
                || authority.compare(expected, Qt::CaseInsensitive) != 0) {
                reject(tunnel, "HTTP/1.1 403 Forbidden\r\n\r\n");
                return;
            }

            // 头只解析一次；余下字节视为隧道 payload，连接阶段不得重入建连。
            tunnel->pending.remove(0, headerEnd + 4);
            // L-2：头与 payload 同一 chunk 到达时，头部检查已经过去，payload
            // 必须当场按上限拦截，否则可以绕过 64 KiB 限制。
            if (tunnel->pending.size() > kMaxPendingPayloadBytes) {
                reject(tunnel, "HTTP/1.1 413 Payload Too Large\r\n\r\n");
                return;
            }
            tunnel->state = Tunnel::State::Connecting;
            connectUpstream(tunnel);
            return;
        }

        // Connected：把客户端数据转发给上游。CONNECT 回 200 之后 TLS ClientHello
        // 与全部 HTTP 请求都由这里发出；必须先读走 client 缓冲区，否则只转发已清空
        // 的 pending，数据永远滞留在客户端 socket 里。
        if (tunnel->state == Tunnel::State::Connected && !tunnel->upstream.isNull()) {
            const QByteArray chunk = client->readAll();
            if (!chunk.isEmpty()) {
                tunnel->pending.append(chunk);
            }
            if (tunnel->pending.size() > kMaxPendingPayloadBytes) {
                reject(tunnel, "HTTP/1.1 413 Payload Too Large\r\n\r\n");
                return;
            }
            forwardPendingToUpstream(tunnel);
            return;
        }

        // Connecting：缓存 CONNECT 头之后到达的 payload，并设上限防止资源放大。
        if (tunnel->state == Tunnel::State::Connecting) {
            const QByteArray chunk = client->readAll();
            if (!chunk.isEmpty()) {
                tunnel->pending.append(chunk);
            }
            if (tunnel->pending.size() > kMaxPendingPayloadBytes) {
                reject(tunnel, "HTTP/1.1 413 Payload Too Large\r\n\r\n");
            }
        }
    }

    // F20：并行、非阻塞地连接所有候选地址。旧实现逐地址 waitForConnected(2s)
    // 会阻塞整个代理事件循环；N 个坏地址串行等待最长 2N 秒。
    // M-07：连接阶段已有在途尝试时禁止重入，否则额外 readyRead 会成倍建连。
    // M-1：先把全部候选 socket 建好并登记，再统一 connectToHost——否则对数字 IP
    // 字面量，connectToHost 可能同步失败并在调用栈内回调 errorOccurred，
    // 首地址失败即提前 reject 释放 tunnel，循环继续解引用已释放对象。
    void connectUpstream(const std::shared_ptr<Tunnel> &tunnel)
    {
        if (tunnel->state != Tunnel::State::Connecting || !tunnel->upstream.isNull()
            || !tunnel->attempts.isEmpty()) {
            return;
        }
        if (m_addresses.isEmpty()) {
            reject(tunnel, "HTTP/1.1 502 Bad Gateway\r\n\r\n");
            return;
        }
        QList<QTcpSocket *> sockets;
        for (int offset = 0; offset < m_addresses.size(); ++offset) {
            const int index = (tunnel->nextIndex + offset) % m_addresses.size();
            auto *socket = new QTcpSocket(this);
            tunnel->attempts.insert(socket, index);
            sockets.append(socket);
        }
        for (QTcpSocket *socket : sockets) {
            if (tunnel->state == Tunnel::State::Rejected) {
                break;  // 前一个地址同步失败已收口（reject 会清空 attempts）
            }
            connect(socket, &QTcpSocket::connected, socket, [this, tunnel, socket]() {
                acceptUpstream(tunnel, socket, tunnel->attempts.value(socket, 0));
            });
            connect(socket, &QTcpSocket::errorOccurred, socket,
                    [this, tunnel, socket](QAbstractSocket::SocketError) {
                        dropAttempt(tunnel, socket, true);
                    });
            QTimer::singleShot(kConnectTimeoutMs, socket, [this, tunnel, socket]() {
                dropAttempt(tunnel, socket, true);
            });
            const int index = tunnel->attempts.value(socket, 0);
            socket->connectToHost(m_addresses.at(index), m_targetPort);
        }
    }

    // 把写缓冲刷到内核后再半关闭（FIN），确保已收到的字节不丢。
    // Qt 的 disconnectFromHost() 不会主动把写缓冲里的数据发出去，
    // 必须先 flush()，等 bytesToWrite() 归零再半关闭。
    void flushAndHalfClose(QTcpSocket *socket)
    {
        if (socket == nullptr) {
            return;
        }
        socket->flush();
        if (socket->bytesToWrite() == 0) {
            socket->disconnectFromHost();
            return;
        }
        connect(socket, &QAbstractSocket::bytesWritten, socket, [socket]() {
            if (socket->bytesToWrite() > 0) {
                return;
            }
            socket->disconnectFromHost();
        });
    }

    // 把暂存的客户端数据转发给上游（连接就绪后调用）。
    void forwardPendingToUpstream(const std::shared_ptr<Tunnel> &tunnel)
    {
        if (tunnel->pending.isEmpty() || tunnel->upstream.isNull()) {
            return;
        }
        const QByteArray payload = tunnel->pending;
        tunnel->pending.clear();
        tunnel->upstream.data()->write(payload);
    }

    void dropAttempt(const std::shared_ptr<Tunnel> &tunnel, QTcpSocket *socket,
                     bool rejectWhenAllFail)
    {
        if (!tunnel->attempts.contains(socket)) {
            return;
        }
        tunnel->attempts.remove(socket);
        socket->disconnect();
        socket->abort();
        socket->deleteLater();
        if (rejectWhenAllFail && tunnel->upstream.isNull() && tunnel->attempts.isEmpty()
            && !tunnel->client.isNull()) {
            reject(tunnel, "HTTP/1.1 502 Bad Gateway\r\n\r\n");
        }
    }

    void acceptUpstream(const std::shared_ptr<Tunnel> &tunnel, QTcpSocket *socket, int index)
    {
        if (!tunnel->attempts.contains(socket) || !tunnel->upstream.isNull()
            || tunnel->client.isNull()) {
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

        tunnel->client.data()->write("HTTP/1.1 200 Connection Established\r\n"
                              "Proxy-Agent: yuny-cdn-proxy\r\n\r\n");
        connect(socket, &QTcpSocket::readyRead, socket, [this, tunnel, socket]() {
            if (!tunnel->client.isNull()) {
                tunnel->client.data()->write(socket->readAll());
            }
        });
        // H-1：上游正常关闭不是错误——先把已收到的字节写给客户端（写缓冲排空后
        // 再半关闭），不能 abort 丢掉最后一段响应。
        connect(socket, &QTcpSocket::disconnected, socket, [this, tunnel, socket]() {
            finishUpstream(tunnel);
        });
        connect(socket, &QTcpSocket::errorOccurred, socket,
                [this, tunnel, socket](QAbstractSocket::SocketError error) {
                    if (error == QAbstractSocket::RemoteHostClosedError) {
                        finishUpstream(tunnel);
                        return;
                    }
                        cleanup(tunnel, true);
                });

        // 置为 Connected 并写出 200 之后，客户端才会发 TLS ClientHello；若在
        // 建连期间已有字节落在 client 缓冲区且不会再次触发 readyRead，这里补排空一次。
        if (!tunnel->client.isNull()) {
            const QByteArray late = tunnel->client.data()->readAll();
            if (!late.isEmpty()) {
                tunnel->pending.append(late);
            }
        }
        if (tunnel->pending.size() > kMaxPendingPayloadBytes) {
            reject(tunnel, "HTTP/1.1 413 Payload Too Large\r\n\r\n");
            return;
        }
        // 头已在上一步从 pending 移除，余下全是 payload：立即补发给上游。
        forwardPendingToUpstream(tunnel);
        // 客户端在隧道建立前就已半关闭：把数据送完后向上游半关闭并收尾。
        if (tunnel->clientClosed) {
            tunnel->upstreamClosed = true;
            flushAndHalfClose(socket);
            if (tunnel->clientClosed) {
                cleanup(tunnel, false);
            }
        }
    }

    // H-1：上游结束（正常 FIN 或真实错误的兜底之外的关闭）→ 把写缓冲排空后
    // 优雅关闭客户端，不丢已经收到的响应字节。
    void finishUpstream(const std::shared_ptr<Tunnel> &tunnel)
    {
        if (tunnel->state == Tunnel::State::Rejected || tunnel->state == Tunnel::State::Closing) {
            return;
        }
        tunnel->state = Tunnel::State::Closing;
        tunnel->upstreamClosed = true;
        if (!tunnel->upstream.isNull()) {
            QTcpSocket *upstream = tunnel->upstream.data();
            tunnel->upstream = nullptr;
            // 上游 FIN 时内核缓冲里可能还剩没读走的数据：必须转发给客户端，
            // 丢弃就等于截断响应（这就是 H-1 的根因）。
            const QByteArray rest = upstream->readAll();
            if (!rest.isEmpty() && !tunnel->client.isNull()) {
                tunnel->client.data()->write(rest);
            }
            upstream->disconnectFromHost();
        }
        if (tunnel->client.isNull()) {
            cleanup(tunnel, false);
            return;
        }
        QTcpSocket *client = tunnel->client.data();
        // disconnectFromHost：先把写缓冲排空再半关闭，已收到的响应不会丢。
        // 不能用 close()：它会丢弃未发送数据并对端发 RST，响应照样被截断。
        // 先把写缓冲刷到内核再半关闭；不立刻回收 socket：OS 发送缓冲里可能
        // 还有未发出的内容，此时 deleteLater 会触发 RST 把它们丢掉。
        // 等对端回 FIN（finishClient）再收尾。
        flushAndHalfClose(client);
        if (tunnel->clientClosed) {
            cleanup(tunnel, false);
        }
    }

    // H-1：客户端结束 → 把已缓存的请求尾包写给上游（不 abort 丢弃），再收尾。
    void finishClient(const std::shared_ptr<Tunnel> &tunnel)
    {
        if (tunnel->state == Tunnel::State::Rejected) {
            return;
        }
        // 上游先关闭时隧道已进入 Closing：客户端随后关闭必须能走到 cleanup，
        // 否则每个正常结束的隧道都会永久留在 m_tunnels 里泄漏两个 socket。
        if (tunnel->state == Tunnel::State::Closing) {
            tunnel->clientClosed = true;
            if (tunnel->upstreamClosed) {
                cleanup(tunnel, false);
            }
            return;
        }
        tunnel->state = Tunnel::State::Closing;
        tunnel->clientClosed = true;
        if (!tunnel->client.isNull()) {
            // 客户端 FIN 可能与最后一段 payload 同批到达：先收进 pending 再转发，
            // 不能直接 readAll() 丢弃（旧实现会截断尾部请求体）。
            const QByteArray tail = tunnel->client.data()->readAll();
            if (!tail.isEmpty()) {
                tunnel->pending.append(tail);
            }
            tunnel->client.data()->disconnectFromHost();
        }
        if (tunnel->pending.size() > kMaxPendingPayloadBytes) {
            cleanup(tunnel, true);
            return;
        }
        if (tunnel->upstream.isNull()) {
            // 上游还在连接中：保留隧道，等 acceptUpstream 把数据补发出去再收尾，
            // 不能在这里拆掉（否则客户端先关闭就会丢掉整段请求体）。
            return;
        }
        forwardPendingToUpstream(tunnel);
        tunnel->upstreamClosed = true;
        QTcpSocket *upstream = tunnel->upstream.data();
        flushAndHalfClose(upstream);  // 先刷写缓冲再向上游半关闭
        if (tunnel->upstreamClosed && tunnel->clientClosed) {
            cleanup(tunnel, false);
        }
    }

    // M-07：拒绝后立即摘除隧道并撤销全部候选，防止后续 readyRead 重入。
    void reject(const std::shared_ptr<Tunnel> &tunnel, const QString &response)
    {
        if (tunnel->client.isNull()) {
            return;
        }
        tunnel->state = Tunnel::State::Rejected;
        m_tunnels.remove(tunnel->client.data());
        const QList<QTcpSocket *> attempts = tunnel->attempts.keys();
        for (QTcpSocket *socket : attempts) {
            socket->disconnect();
            socket->abort();
            socket->deleteLater();
        }
        tunnel->attempts.clear();
        QTcpSocket *client = tunnel->client.data();
        tunnel->client = nullptr;
        client->disconnect();
        client->write(response.toUtf8());
        client->flush();
        client->disconnectFromHost();
        client->deleteLater();
        if (!tunnel->upstream.isNull()) {
            QTcpSocket *upstream = tunnel->upstream.data();
            tunnel->upstream = nullptr;
            upstream->disconnect();
            upstream->abort();
            upstream->deleteLater();
        }
    }

    // abortSockets=true：真实错误，立即丢弃缓冲并断开。
    // abortSockets=false：正常收尾，已排空的写缓冲不再丢弃。
    void cleanup(const std::shared_ptr<Tunnel> &tunnel, bool abortSockets)
    {
        if (tunnel == nullptr) {
            return;
        }
        if (!tunnel->client.isNull()) {
            m_tunnels.remove(tunnel->client.data());
        }
        const QList<QTcpSocket *> attempts = tunnel->attempts.keys();
        for (QTcpSocket *socket : attempts) {
            socket->disconnect();
            if (abortSockets) {
                socket->abort();
            }
            socket->deleteLater();
        }
        tunnel->attempts.clear();
        if (!tunnel->upstream.isNull()) {
            QTcpSocket *upstream = tunnel->upstream.data();
            tunnel->upstream = nullptr;
            upstream->disconnect();
            if (abortSockets) {
                upstream->abort();
            } else {
                upstream->flush();
                upstream->disconnectFromHost();
            }
            upstream->deleteLater();
        }
        if (!tunnel->client.isNull()) {
            QTcpSocket *client = tunnel->client.data();
            tunnel->client = nullptr;
            client->disconnect();
            if (abortSockets) {
                client->abort();
            } else {
                client->flush();
                client->disconnectFromHost();
            }
            client->deleteLater();
        }
    }

    ConnectProxy *m_owner = nullptr;
    QTcpServer m_server;
    QStringList m_addresses;
    quint16 m_targetPort = kTargetPort;
    QHash<QTcpSocket *, std::shared_ptr<Tunnel>> m_tunnels;
};

ConnectProxy::ConnectProxy(QObject *parent)
    : QObject(parent), d(new Impl(this))
{
}

ConnectProxy::~ConnectProxy()
{
    d->stop();
    delete d;
    d = nullptr;
}

bool ConnectProxy::start(quint16 port, const QStringList &addresses, quint16 targetPort)
{
    return d->start(port, addresses, targetPort);
}

void ConnectProxy::stop()
{
    d->stop();
}

quint16 ConnectProxy::serverPort() const
{
    return d->serverPort();
}

quint16 ConnectProxy::applyConfig(quint16 port, const QStringList &addresses)
{
    return d->applyConfig(port, addresses);
}

} // namespace net::cdn
