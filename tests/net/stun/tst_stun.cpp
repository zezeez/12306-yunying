#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QStringList>
#include <QUdpSocket>

#include "core/log/log_bus.h"
#include "net/stun/stunclient.h"
#include "net/stun/stunprotocol.h"

namespace {

template <typename Predicate>
bool waitFor(Predicate predicate, int waitMs = 3000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < waitMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return predicate();
}

// 假 STUN 服务器：收到 Binding Request 后回一个带 XOR-MAPPED-ADDRESS 的
// Success 响应，地址里的 txid 从请求原样回填，保证能通过客户端的严格校验。
class FakeStunServer : public QUdpSocket
{
    Q_OBJECT
public:
    explicit FakeStunServer(QObject *parent = nullptr)
        : QUdpSocket(parent)
    {
        bind(QHostAddress::LocalHost, 0);
        connect(this, &QUdpSocket::readyRead, this, &FakeStunServer::onReadyRead);
    }

    quint16 port() const { return localPort(); }

    // failMode=true 时回一个 magic cookie 被破坏的包，客户端应判定失败。
    void setCorruptReplies(bool corrupt) { m_corrupt = corrupt; }
    int receivedCount() const { return m_received; }

private slots:
    void onReadyRead()
    {
        while (hasPendingDatagrams()) {
            QByteArray request(pendingDatagramSize(), Qt::Uninitialized);
            QHostAddress sender;
            quint16 senderPort = 0;
            readDatagram(request.data(), request.size(), &sender, &senderPort);
            ++m_received;
            if (request.size() < net::stun::kHeaderSize) {
                continue;
            }

            const QByteArray txid = request.mid(8, 12);
            using namespace net::stun;
            const quint16 mappedPort = 54321;
            const quint32 mappedIp = 0x7F000001u; // 127.0.0.1，避免测试依赖公网
            QByteArray attr;
            attr.append(static_cast<char>(0)); // reserved
            attr.append(static_cast<char>(1)); // IPv4
            appendU16(attr, static_cast<quint16>(mappedPort
                      ^ static_cast<quint16>(kMagicCookie >> 16)));
            appendU32(attr, mappedIp ^ kMagicCookie);

            QByteArray reply;
            appendU16(reply, kBindingSuccess);
            appendU16(reply, static_cast<quint16>(4 + attr.size()));
            appendU32(reply, m_corrupt ? 0u : kMagicCookie);
            reply.append(txid);
            appendU16(reply, kAttrXorMappedAddress);
            appendU16(reply, static_cast<quint16>(attr.size()));
            reply.append(attr);

            writeDatagram(reply, sender, senderPort);
        }
    }

private:
    bool m_corrupt = false;
    int m_received = 0;
};

} // namespace

class StunTest : public QObject
{
    Q_OBJECT

private slots:
    void protocolIpv4XorDecode();
    void protocolRejectsBadCookie();
    void protocolRejectsBadTxid();
    void protocolErrorResponse();

    void defaultServerList();
    void fetchReturnsMappedIp();
    void fetchCorruptReplyYieldsEmpty();
    void abortDoesNotInvokeCallback();
    void serverUsesLiteralHost();
    void fallbackToNextServer();
};

void StunTest::protocolIpv4XorDecode()
{
    using namespace net::stun;
    const QByteArray txid(12, static_cast<char>(0xA5));
    const quint16 port = 43210;
    const quint32 ip = 0xCB007107u; // 203.0.113.7

    QByteArray attr;
    attr.append(static_cast<char>(0));
    attr.append(static_cast<char>(1));
    appendU16(attr, static_cast<quint16>(port ^ static_cast<quint16>(kMagicCookie >> 16)));
    appendU32(attr, ip ^ kMagicCookie);
    QByteArray msg;
    appendU16(msg, kBindingSuccess);
    appendU16(msg, static_cast<quint16>(4 + attr.size()));
    appendU32(msg, kMagicCookie);
    msg.append(txid);
    appendU16(msg, kAttrXorMappedAddress);
    appendU16(msg, static_cast<quint16>(attr.size()));
    msg.append(attr);

    const ParsedResponse parsed = parseResponse(msg, txid);
    QVERIFY(parsed.ok);
    QCOMPARE(parsed.port, port);
    QCOMPARE(parsed.address.toString(), QStringLiteral("203.0.113.7"));
}

void StunTest::protocolRejectsBadCookie()
{
    using namespace net::stun;
    const QByteArray txid(12, static_cast<char>(0xA5));
    QByteArray msg;
    appendU16(msg, kBindingSuccess);
    appendU16(msg, 0);
    appendU32(msg, 0u); // 破坏 cookie
    msg.append(txid);
    QVERIFY(!parseResponse(msg, txid).ok);
}

void StunTest::protocolRejectsBadTxid()
{
    using namespace net::stun;
    const QByteArray txid(12, static_cast<char>(0xA5));
    QByteArray msg;
    appendU16(msg, kBindingSuccess);
    appendU16(msg, 0);
    appendU32(msg, kMagicCookie);
    msg.append(txid);
    QByteArray wrongTxid = txid;
    wrongTxid[0] = static_cast<char>(0x00);
    QVERIFY(!parseResponse(msg, wrongTxid).ok);
}

void StunTest::protocolErrorResponse()
{
    using namespace net::stun;
    const QByteArray txid(12, static_cast<char>(0xA5));
    QByteArray reason("Bad request");
    QByteArray value;
    value.append(static_cast<char>(0));
    value.append(static_cast<char>(0));
    value.append(static_cast<char>(4)); // 400
    value.append(static_cast<char>(0));
    value.append(reason);
    while ((value.size() % 4) != 0) {
        value.append(static_cast<char>(0));
    }
    QByteArray msg;
    appendU16(msg, kBindingError);
    appendU16(msg, static_cast<quint16>(4 + value.size()));
    appendU32(msg, kMagicCookie);
    msg.append(txid);
    appendU16(msg, kAttrErrorCode);
    appendU16(msg, static_cast<quint16>(value.size()));
    msg.append(value);

    const ParsedResponse parsed = parseResponse(msg, txid);
    QVERIFY(!parsed.ok);
    QCOMPARE(parsed.errorCode, 400);
}

void StunTest::defaultServerList()
{
    const QList<net::stun::ServerSpec> servers = net::stun::defaultServers();
    QStringList endpoints;
    for (const net::stun::ServerSpec &server : servers) {
        endpoints.append(server.host + QStringLiteral(":") + QString::number(server.port));
    }
    // 国内可达的服务器在前，避免 Google 域名在 DNS 阶段耗尽预算。
    const QStringList expected{
        QStringLiteral("stun.chat.bilibili.com:3478"),
        QStringLiteral("stun.cloudflare.com:3478"),
        QStringLiteral("stun.miwifi.com:3478"),
        QStringLiteral("stun.l.google.com:19302"),
        QStringLiteral("stun1.l.google.com:19302"),
        QStringLiteral("stun2.l.google.com:19302"),
        QStringLiteral("stun3.l.google.com:19302"),
        QStringLiteral("stun4.l.google.com:19302"),
    };
    QCOMPARE(endpoints, expected);
}

void StunTest::fetchReturnsMappedIp()
{
    FakeStunServer server;
    core::LogBus log;
    net::StunClient client(log, nullptr, QStringLiteral("127.0.0.1"), server.port());

    QString result;
    int calls = 0;
    client.fetch([&](const QString &ip) {
        result = ip;
        ++calls;
    });

    QVERIFY(waitFor([&]() { return calls > 0; }));
    QCOMPARE(calls, 1);
    QCOMPARE(result, QStringLiteral("127.0.0.1"));
    QVERIFY(!client.isPending());
}

void StunTest::fetchCorruptReplyYieldsEmpty()
{
    FakeStunServer server;
    server.setCorruptReplies(true);
    core::LogBus log;
    net::StunClient client(log, nullptr, QStringLiteral("127.0.0.1"), server.port());

    QString result = QStringLiteral("sentinel");
    int calls = 0;
    client.fetch([&](const QString &ip) {
        result = ip;
        ++calls;
    });

    // 损坏回包会被忽略，最终超时回调空串（重试 3 次，每次 3 秒太久；
    // 这里只验证"损坏回包不会被当成成功"，不等待完整超时）。
    QVERIFY(waitFor([&]() { return server.receivedCount() >= 1; }));
    QCOMPARE(result, QStringLiteral("sentinel")); // 未误判成功
    client.abort();
    QCOMPARE(calls, 0); // abort 后不再回调
}

void StunTest::abortDoesNotInvokeCallback()
{
    // 用一个不会回包的服务器地址制造在途请求。
    FakeStunServer server; // 正常回包，但我们立即 abort，回调不应触发
    core::LogBus log;
    net::StunClient client(log, nullptr, QStringLiteral("127.0.0.1"), server.port());

    int calls = 0;
    client.fetch([&](const QString &) { ++calls; });
    client.abort();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    QCOMPARE(calls, 0);
    QVERIFY(!client.isPending());
}

void StunTest::serverUsesLiteralHost()
{
    // 直接给 IP 字面量作为 host（覆盖生产用域名之外的路径）。
    FakeStunServer server;
    core::LogBus log;
    net::StunClient client(log, nullptr, QStringLiteral("127.0.0.1"), server.port());
    QString result;
    client.fetch([&](const QString &ip) { result = ip; });
    QVERIFY(waitFor([&]() { return !result.isEmpty(); }));
    QCOMPARE(result, QStringLiteral("127.0.0.1"));
}

void StunTest::fallbackToNextServer()
{
    // 第一台是无应答的 UDP 端口，第二台是正常的假服务器：必须自动切换。
    FakeStunServer alive;
    core::LogBus log;
    net::StunClient client(log, nullptr,
                           net::StunClient::ServerList{
                               { QStringLiteral("127.0.0.1"), 19999 },
                               { QStringLiteral("127.0.0.1"), alive.port() },
                           });

    QString result;
    int calls = 0;
    client.fetch([&](const QString &ip) {
        result = ip;
        ++calls;
    });

    QVERIFY(waitFor([&]() { return calls > 0; }, 6000));
    QCOMPARE(calls, 1);
    QCOMPARE(result, QStringLiteral("127.0.0.1"));
    QVERIFY(alive.receivedCount() >= 1); // 确实打到了第二台
    QVERIFY(!client.isPending());
}

QTEST_MAIN(StunTest)
#include "tst_stun.moc"
