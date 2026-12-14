// 独立的 STUN 连通性验证工具。
//
// 流程：解析服务器域名 -> 构造 RFC 5389 Binding Request -> UDP 发送 ->
// 校验响应（magic cookie / transaction id / 消息类型）-> 解析
// XOR-MAPPED-ADDRESS，得到客户端的公网 IP 与端口。
//
// 用法：
//   stun-test [host[:port]] [-t 超时毫秒] [-r 重试次数] [--json]
//   stun-test --all              # 逐台探测默认清单里的全部服务器
//   stun-test --self-test        # 不联网，验证协议编解码实现本身
//
// 不给 host 时按默认清单顺序探测，第一台成功即停止（与组件行为一致）。
//
// 退出码：0 成功；1 探测失败；2 参数错误。

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDnsLookup>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QUdpSocket>

#include <cstdint>

// 协议编解码与服务器清单复用 net 域的共享头，避免工具与产品实现漂移。
#include "net/stun/stunprotocol.h"
#include "net/stun/stunservers.h"

using namespace net::stun;

namespace {

// 生成随机事务 ID 后委托共享协议头构造 Binding Request。
QByteArray buildBindingRequest(QByteArray &txid)
{
    txid.resize(12);
    QRandomGenerator *rng = QRandomGenerator::global();
    for (int i = 0; i < 12; ++i) {
        txid[i] = static_cast<char>(rng->bounded(256));
    }
    return net::stun::buildBindingRequest(txid);
}


// ---- 域名解析 ------------------------------------------------------------

struct ResolveResult
{
    QHostAddress address;
    QString error;
    QString via;
};

ResolveResult resolveServer(const QString &host)
{
    ResolveResult out;

    // 直接给了 IP 字面量就跳过 DNS。
    const QHostAddress literal(host);
    if (!literal.isNull()) {
        out.address = literal;
        out.via = QStringLiteral("literal IP");
        return out;
    }

    // 用系统解析器（与浏览器/系统行为一致），优先取 IPv4 记录。
    const QHostInfo info = QHostInfo::fromName(host);
    if (info.error() != QHostInfo::NoError) {
        out.error = info.errorString();
        return out;
    }
    const QList<QHostAddress> addresses = info.addresses();
    for (const QHostAddress &address : addresses) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol) {
            out.address = address;
            out.via = QStringLiteral("DNS A record");
            return out;
        }
    }
    if (!addresses.isEmpty()) {
        out.address = addresses.first();
        out.via = QStringLiteral("DNS AAAA record");
        return out;
    }

    out.error = QStringLiteral("DNS returned no address for host");
    return out;
}

// ---- UDP 收发 ------------------------------------------------------------

struct ExchangeResult
{
    bool ok = false;
    QByteArray data;
    qint64 rttMs = 0;
    QString error;
    QHostAddress responder;
    quint16 responderPort = 0;
};

ExchangeResult exchange(const QHostAddress &server, quint16 port,
                        const QByteArray &request, int timeoutMs)
{
    ExchangeResult out;
    QUdpSocket socket;
    QEventLoop loop;
    QByteArray response;
    bool received = false;
    QElapsedTimer timer;

    // Windows 上未显式绑定的 QUdpSocket 会被建成双栈套接字，收到的 IPv4 响应
    // 其 sender 是 ::ffff:1.2.3.4 形式，与纯 IPv4 的 server 严格比较不相等，
    // 会把正常回包当成"别人的包"丢弃。按服务器地址族显式绑定消除这一歧义。
    const QHostAddress bindAddress = (server.protocol() == QAbstractSocket::IPv6Protocol)
                                         ? QHostAddress(QHostAddress::AnyIPv6)
                                         : QHostAddress(QHostAddress::AnyIPv4);
    if (!socket.bind(bindAddress, 0)) {
        out.error = QStringLiteral("UDP bind failed: %1").arg(socket.errorString());
        return out;
    }

    // 只接受来自目标服务器:端口的报文，避免误收其他 UDP 流量。
    QObject::connect(&socket, &QUdpSocket::readyRead, &socket, [&]() {
        while (socket.hasPendingDatagrams()) {
            const qint64 pending = socket.pendingDatagramSize();
            QByteArray buffer(static_cast<int>(pending), Qt::Uninitialized);
            QHostAddress sender;
            quint16 senderPort = 0;
            const qint64 n = socket.readDatagram(buffer.data(), buffer.size(), &sender, &senderPort);
            // isEqual 默认容忍 IPv4-mapped IPv6（::ffff:x.x.x.x）与纯 IPv4 的等价。
            const bool sameSender = sender.isEqual(server);
            if (n <= 0 || !sameSender || senderPort != port) {
                continue;
            }
            buffer.resize(static_cast<int>(n));
            response = buffer;
            out.responder = sender;
            out.responderPort = senderPort;
            received = true;
            loop.quit();
            return;
        }
    });

    timer.start();
    const qint64 sent = socket.writeDatagram(request, server, port);
    if (sent != request.size()) {
        out.error = QStringLiteral("send failed: %1").arg(socket.errorString());
        return out;
    }

    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();

    if (!received) {
        out.error = QStringLiteral("no response within %1 ms").arg(timeoutMs);
        return out;
    }
    out.ok = true;
    out.data = response;
    out.rttMs = timer.elapsed();
    return out;
}

// ---- 目标地址解析（host[:port] / [IPv6]:port）----------------------------

struct Target
{
    QString host = QStringLiteral("stun.l.google.com");
    quint16 port = 19302;
    QString error;
};

Target parseTarget(const QString &text)
{
    Target out;
    if (text.isEmpty()) {
        return out;
    }

    const int closeBracket = text.lastIndexOf(QLatin1Char(']'));
    const int colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon > closeBracket) {
        bool ok = false;
        const int port = text.mid(colon + 1).toInt(&ok);
        if (!ok || port < 1 || port > 65535) {
            out.error = QStringLiteral("invalid port in target '%1'").arg(text);
            return out;
        }
        out.port = static_cast<quint16>(port);
        out.host = text.left(colon);
        if (out.host.startsWith(QLatin1Char('[')) && out.host.endsWith(QLatin1Char(']'))) {
            out.host = out.host.mid(1, out.host.size() - 2);
        }
    } else {
        out.host = text;
    }
    return out;
}

// ---- 单台探测结果 --------------------------------------------------------

struct Outcome
{
    bool ok = false;
    QString server;
    QString resolved;
    QString via;
    QString error;
    ParsedResponse parsed;
    ExchangeResult exchange;
    int attempts = 0;
};

QJsonObject outcomeJson(const Outcome &o)
{
    QJsonObject json;
    json.insert(QStringLiteral("server"), o.server);
    json.insert(QStringLiteral("resolved"), o.resolved);
    json.insert(QStringLiteral("ok"), o.ok);
    json.insert(QStringLiteral("attempts"), o.attempts);
    if (o.ok) {
        json.insert(QStringLiteral("publicIp"), o.parsed.address.toString());
        json.insert(QStringLiteral("publicPort"), o.parsed.port);
        json.insert(QStringLiteral("mappedVia"), o.parsed.addressSource);
        json.insert(QStringLiteral("rttMs"), o.exchange.rttMs);
        json.insert(QStringLiteral("responder"),
                    o.exchange.responder.toString() + QStringLiteral(":")
                        + QString::number(o.exchange.responderPort));
    } else {
        json.insert(QStringLiteral("error"),
                    o.error.isEmpty() ? QStringLiteral("probe failed") : o.error);
    }
    return json;
}

// ---- 自检：不联网验证协议编解码 ------------------------------------------

int runSelfTest(QTextStream &out)
{
    out << "STUN protocol self-test (offline vectors)\n";
    int failed = 0;
    const auto check = [&](const QString &name, bool condition) {
        out << (condition ? "  PASS  " : "  FAIL  ") << name << "\n";
        if (!condition) {
            ++failed;
        }
    };

    // 构造一个 IPv4 Binding Success：203.0.113.7:43210。
    const QByteArray txid(12, static_cast<char>(0xA5));
    const quint16 port = 43210;
    const quint32 ip = 0xCB007107u; // 203.0.113.7
    const quint16 xport = static_cast<quint16>(port ^ static_cast<quint16>(kMagicCookie >> 16));
    const quint32 xip = ip ^ kMagicCookie;

    QByteArray ipv4Attr;
    ipv4Attr.append(static_cast<char>(0)); // reserved
    ipv4Attr.append(static_cast<char>(1)); // IPv4
    appendU16(ipv4Attr, xport);
    appendU32(ipv4Attr, xip);

    QByteArray ipv4Msg;
    appendU16(ipv4Msg, kBindingSuccess);
    appendU16(ipv4Msg, static_cast<quint16>(4 + ipv4Attr.size()));
    appendU32(ipv4Msg, kMagicCookie);
    ipv4Msg.append(txid);
    appendU16(ipv4Msg, kAttrXorMappedAddress);
    appendU16(ipv4Msg, static_cast<quint16>(ipv4Attr.size()));
    ipv4Msg.append(ipv4Attr);

    const ParsedResponse decoded = parseResponse(ipv4Msg, txid);
    check(QStringLiteral("IPv4 XOR-MAPPED-ADDRESS decode"),
          decoded.ok && decoded.port == port && decoded.address.toString() == QStringLiteral("203.0.113.7"));

    // 旧版 MAPPED-ADDRESS 兜底。
    QByteArray mappedAttr;
    mappedAttr.append(static_cast<char>(0));
    mappedAttr.append(static_cast<char>(1));
    appendU16(mappedAttr, port);
    appendU32(mappedAttr, ip);
    QByteArray mappedMsg;
    appendU16(mappedMsg, kBindingSuccess);
    appendU16(mappedMsg, static_cast<quint16>(4 + mappedAttr.size()));
    appendU32(mappedMsg, kMagicCookie);
    mappedMsg.append(txid);
    appendU16(mappedMsg, kAttrMappedAddress);
    appendU16(mappedMsg, static_cast<quint16>(mappedAttr.size()));
    mappedMsg.append(mappedAttr);
    const ParsedResponse mapped = parseResponse(mappedMsg, txid);
    check(QStringLiteral("MAPPED-ADDRESS fallback decode"),
          mapped.ok && mapped.port == port && mapped.address.toString() == QStringLiteral("203.0.113.7"));

    // 篡改 magic cookie / transaction id 必须被拒绝。
    QByteArray badCookie = ipv4Msg;
    badCookie[4] = static_cast<char>(0x00);
    check(QStringLiteral("reject wrong magic cookie"), !parseResponse(badCookie, txid).ok);

    QByteArray wrongTxid = txid;
    wrongTxid[0] = static_cast<char>(0x00);
    check(QStringLiteral("reject mismatched transaction id"), !parseResponse(ipv4Msg, wrongTxid).ok);

    // Error Response 必须被识别，且解析出错误码。
    QByteArray reason("Bad request");
    QByteArray errorValue;
    errorValue.append(static_cast<char>(0));
    errorValue.append(static_cast<char>(0));
    errorValue.append(static_cast<char>(4)); // 400
    errorValue.append(static_cast<char>(0));
    errorValue.append(reason);
    while ((errorValue.size() % 4) != 0) {
        errorValue.append(static_cast<char>(0));
    }
    QByteArray errorMsg;
    appendU16(errorMsg, kBindingError);
    appendU16(errorMsg, static_cast<quint16>(4 + errorValue.size()));
    appendU32(errorMsg, kMagicCookie);
    errorMsg.append(txid);
    appendU16(errorMsg, kAttrErrorCode);
    appendU16(errorMsg, static_cast<quint16>(errorValue.size()));
    errorMsg.append(errorValue);
    const ParsedResponse errorParsed = parseResponse(errorMsg, txid);
    check(QStringLiteral("recognize error response code 400"),
          !errorParsed.ok && errorParsed.errorCode == 400);

    // IPv6 XOR-MAPPED-ADDRESS：2001:db8::1:1234。
    const QByteArray txid6(12, static_cast<char>(0x3C));
    const quint8 plain6[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                                0, 0, 0, 0, 0, 0, 0, 0x01 };
    QByteArray mask6;
    appendU32(mask6, kMagicCookie);
    mask6.append(txid6);
    QByteArray ipv6Attr;
    ipv6Attr.append(static_cast<char>(0));
    ipv6Attr.append(static_cast<char>(2)); // IPv6
    appendU16(ipv6Attr, static_cast<quint16>(1234 ^ static_cast<quint16>(kMagicCookie >> 16)));
    for (int i = 0; i < 16; ++i) {
        ipv6Attr.append(static_cast<char>(plain6[i] ^ static_cast<quint8>(mask6[i])));
    }
    QByteArray ipv6Msg;
    appendU16(ipv6Msg, kBindingSuccess);
    appendU16(ipv6Msg, static_cast<quint16>(4 + ipv6Attr.size()));
    appendU32(ipv6Msg, kMagicCookie);
    ipv6Msg.append(txid6);
    appendU16(ipv6Msg, kAttrXorMappedAddress);
    appendU16(ipv6Msg, static_cast<quint16>(ipv6Attr.size()));
    ipv6Msg.append(ipv6Attr);
    const ParsedResponse decoded6 = parseResponse(ipv6Msg, txid6);
    check(QStringLiteral("IPv6 XOR-MAPPED-ADDRESS decode"),
          decoded6.ok && decoded6.port == 1234
              && decoded6.address.toString() == QStringLiteral("2001:db8::1"));

    out << (failed == 0 ? "SELF-TEST: PASS\n" : "SELF-TEST: FAIL\n");
    return failed == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("stun-test"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.0"));

    QTextStream out(stdout);
    QTextStream err(stderr);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Standalone STUN (RFC 5389) binding probe"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("server"),
                                 QStringLiteral("STUN server host[:port] (default: stun.l.google.com:19302)"),
                                 QStringLiteral("[host[:port]]"));
    const QCommandLineOption timeoutOption({ QStringLiteral("t"), QStringLiteral("timeout") },
                                           QStringLiteral("per-attempt timeout in ms"),
                                           QStringLiteral("ms"),
                                           QStringLiteral("3000"));
    const QCommandLineOption retriesOption({ QStringLiteral("r"), QStringLiteral("retries") },
                                           QStringLiteral("number of attempts"),
                                           QStringLiteral("n"),
                                           QStringLiteral("2"));
    const QCommandLineOption jsonOption(QStringLiteral("json"),
                                        QStringLiteral("emit a single JSON object"));
    const QCommandLineOption selfTestOption(QStringLiteral("self-test"),
                                            QStringLiteral("run offline protocol self-test"));
    const QCommandLineOption allOption(QStringLiteral("all"),
                                       QStringLiteral("probe every default STUN server"));
    parser.addOption(timeoutOption);
    parser.addOption(retriesOption);
    parser.addOption(jsonOption);
    parser.addOption(selfTestOption);
    parser.addOption(allOption);
    parser.process(app);

    if (parser.isSet(selfTestOption)) {
        return runSelfTest(out);
    }

    bool ok = false;
    const int timeoutMs = parser.value(timeoutOption).toInt(&ok);
    if (!ok || timeoutMs < 100 || timeoutMs > 60000) {
        err << "Invalid --timeout value\n";
        return 2;
    }
    const int retries = parser.value(retriesOption).toInt(&ok);
    if (!ok || retries < 1 || retries > 20) {
        err << "Invalid --retries value\n";
        return 2;
    }

    const QStringList positional = parser.positionalArguments();
    const bool allServers = parser.isSet(allOption);
    if (allServers && !positional.isEmpty()) {
        err << "--all cannot be combined with a positional server\n";
        return 2;
    }

    QList<Target> targets;
    if (positional.isEmpty()) {
        // 默认走共享清单，顺序与 net::StunClient 的故障转移一致。
        const QList<net::stun::ServerSpec> defaults = net::stun::defaultServers();
        for (const net::stun::ServerSpec &spec : defaults) {
            Target target;
            target.host = spec.host;
            target.port = spec.port;
            targets.append(target);
        }
    } else {
        const Target target = parseTarget(positional.first());
        if (!target.error.isEmpty()) {
            err << target.error << "\n";
            return 2;
        }
        targets.append(target);
    }

    const bool quiet = parser.isSet(jsonOption);
    QList<Outcome> outcomes;
    for (const Target &target : targets) {
        Outcome result;
        result.server = target.host + QStringLiteral(":") + QString::number(target.port);

        const ResolveResult resolved = resolveServer(target.host);
        if (resolved.address.isNull()) {
            result.error = QStringLiteral("DNS resolution failed: %1").arg(resolved.error);
            outcomes.append(result);
            if (!quiet && !allServers) {
                err << "DNS resolution failed for " << target.host << ": " << resolved.error << "\n";
            }
            continue;
        }
        result.resolved = resolved.address.toString();
        result.via = resolved.via;

        QByteArray txid;
        const QByteArray request = buildBindingRequest(txid);
        if (!quiet) {
            out << "STUN probe -> " << result.server << "\n";
            out << "  Resolved : " << result.resolved << " (" << result.via << ")\n";
            out << "  Request  : Binding Request, " << request.size()
                << " bytes, txid=" << txid.toHex() << "\n";
        }

        ExchangeResult exchangeResult;
        ParsedResponse parsed;
        for (int attempt = 1; attempt <= retries; ++attempt) {
            result.attempts = attempt;
            exchangeResult = exchange(resolved.address, target.port, request, timeoutMs);
            if (!exchangeResult.ok) {
                if (!quiet) {
                    out << "  Attempt " << attempt << '/' << retries << ": "
                        << exchangeResult.error << "\n";
                }
                parsed.error = exchangeResult.error;
                continue;
            }
            parsed = parseResponse(exchangeResult.data, txid);
            if (parsed.ok) {
                break;
            }
            if (!quiet) {
                out << "  Attempt " << attempt << '/' << retries << ": invalid response - "
                    << parsed.error << "\n";
            }
        }

        result.ok = parsed.ok;
        result.parsed = parsed;
        result.exchange = exchangeResult;
        if (!result.ok) {
            result.error = parsed.error.isEmpty() ? QStringLiteral("probe failed") : parsed.error;
        }
        outcomes.append(result);

        if (!quiet) {
            if (result.ok) {
                out << "  Response : Binding Success (0x0101), " << exchangeResult.data.size()
                    << " bytes, RTT " << exchangeResult.rttMs << " ms\n";
                out << "  Public   : " << parsed.address.toString() << ':' << parsed.port
                    << " [" << parsed.addressSource << "]\n";
                out << "  Attributes: " << parsed.attributes.join(QStringLiteral(", ")) << "\n";
            }
            if (allServers) {
                out << (result.ok ? "RESULT: PASS - " : "RESULT: FAIL - ") << result.server;
                if (!result.ok) {
                    out << " (" << result.error << ")";
                }
                out << "\n";
            }
        }
        if (result.ok && !allServers) {
            if (!quiet) {
                out << "RESULT: PASS\n";
            }
            break;
        }
    }

    bool anyOk = false;
    for (const Outcome &o : outcomes) {
        if (o.ok) {
            anyOk = true;
            break;
        }
    }

    if (quiet) {
        if (allServers) {
            QJsonArray array;
            for (const Outcome &o : outcomes) {
                array.append(outcomeJson(o));
            }
            QJsonObject json;
            json.insert(QStringLiteral("ok"), anyOk);
            json.insert(QStringLiteral("servers"), array);
            out << QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact)) << "\n";
        } else if (!outcomes.isEmpty()) {
            out << QString::fromUtf8(QJsonDocument(outcomeJson(outcomes.first()))
                                         .toJson(QJsonDocument::Compact))
                << "\n";
        }
        return anyOk ? 0 : 1;
    }

    if (!anyOk) {
        if (allServers) {
            out << "ALL SERVERS FAILED\n";
        } else if (!outcomes.isEmpty()) {
            out << "RESULT: FAIL - " << outcomes.first().error << "\n";
        }
        return 1;
    }
    return 0;
}
