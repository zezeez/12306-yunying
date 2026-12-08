#include "net/cdn/cdnproxy.h"

#include <QCoreApplication>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>

#include <cstdio>

namespace {

struct Tunnel
{
    QTcpSocket *client = nullptr;
    QTcpSocket *upstream = nullptr;
    QByteArray pending;
    int nextIndex = 0;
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
            return false;
        }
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
        if (tunnel->upstream != nullptr) {
            tunnel->upstream->write(tunnel->client->readAll());
            return;
        }

        tunnel->pending.append(tunnel->client->readAll());
        const int headerEnd = static_cast<int>(tunnel->pending.indexOf("\r\n\r\n"));
        if (headerEnd < 0) {
            if (tunnel->pending.size() > 8192) {
                reject(tunnel, "HTTP/1.1 431 Request Header Fields Too Large\r\n\r\n");
            }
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

        if (!connectUpstream(tunnel)) {
            reject(tunnel, "HTTP/1.1 502 Bad Gateway\r\n\r\n");
            return;
        }

        tunnel->client->write("HTTP/1.1 200 Connection Established\r\n"
                              "Proxy-Agent: yunying-cdn-proxy\r\n\r\n");
        connect(tunnel->upstream, &QTcpSocket::readyRead, this, [this, tunnel]() {
            if (m_tunnels.contains(tunnel->client)) {
                tunnel->client->write(tunnel->upstream->readAll());
            }
        });
        connect(tunnel->upstream, &QTcpSocket::disconnected, this, [this, tunnel]() {
            if (m_tunnels.contains(tunnel->client)) {
                tunnel->client->disconnectFromHost();
            }
        });
        connect(tunnel->upstream, &QTcpSocket::errorOccurred, this, [this, tunnel]() {
            cleanup(tunnel);
        });

        const QByteArray rest = tunnel->pending.mid(headerEnd + 4);
        tunnel->pending.clear();
        if (!rest.isEmpty()) {
            tunnel->upstream->write(rest);
        }
    }

    bool connectUpstream(Tunnel *tunnel)
    {
        for (int offset = 0; offset < m_addresses.size(); ++offset) {
            const int index = (tunnel->nextIndex + offset) % m_addresses.size();
            auto *upstream = new QTcpSocket(this);
            upstream->connectToHost(m_addresses.at(index), net::cdn::kTargetPort);
            if (upstream->waitForConnected(2000)) {
                tunnel->upstream = upstream;
                tunnel->nextIndex = (index + 1) % m_addresses.size();
                return true;
            }
            upstream->deleteLater();
        }
        return false;
    }

    void reject(Tunnel *tunnel, const QByteArray &response)
    {
        if (m_tunnels.contains(tunnel->client)) {
            tunnel->client->write(response);
            tunnel->client->disconnectFromHost();
        }
    }

    void cleanup(Tunnel *tunnel)
    {
        if (tunnel == nullptr || !m_tunnels.contains(tunnel->client)) {
            return;
        }
        m_tunnels.remove(tunnel->client);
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
