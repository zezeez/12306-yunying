#include "lib/ntp/include/ntp.h"

#include "core/domain/literals.h"
#include "core/protocol/ntp_protocol.h"

#include <QDateTime>
#include <QNetworkDatagram>
#include <QTimer>

namespace {

// 应答超时：公共 NTP 服务器正常在 1 秒内应答，5 秒足够覆盖网络抖动。
constexpr int kReplyTimeoutMs = 5000;

qint64 currentUnixMs()
{
    return QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();
}

} // namespace

Ntp::Ntp(QObject *parent) : QObject(parent)
{
    udp = nullptr;
    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);
    connect(m_timeout, &QTimer::timeout, this, [this]() {
        postMessage(_("从服务器同步时间失败，服务器没有应答"));
        clearUdp();
    });
}

Ntp::~Ntp()
{

}

void Ntp::setLogBus(core::LogBus *bus)
{
    m_logBus = bus;
}

void Ntp::postMessage(const QString &message)
{
    if (m_logBus) {
        m_logBus->post(message);
    }
}

void Ntp::setupUdp()
{
    if (!udp) {
        udp = new QUdpSocket;
        connect(udp, &QUdpSocket::readyRead,
                this, &Ntp::receive);
        connect(udp, &QUdpSocket::stateChanged,
                this, &Ntp::socketStateChanged);
    }
}

void Ntp::clearUdp()
{
    m_timeout->stop();
    if (udp) {
        udp->disconnectFromHost();
        udp->deleteLater();
        udp = nullptr;
    }
}

void Ntp::syncTime(const QString &server)
{
    if (server.isEmpty()) {
        return;
    }
    // 上一次请求可能还挂在半路上（没收到应答就又点了一次）：
    // 先把它收干净，避免两个请求共用一个 socket、应答对不上号。
    clearUdp();
    serverV4 = server;
    setupUdp();
    udp->connectToHost(serverV4, NTPPORT);
}

QString Ntp::server()
{
    return serverV4;
}

void Ntp::send()
{
    if (!udp) {
        return;
    }
    // 客户端把自己的发送时刻放进报文的 transmit 字段；服务器会把这一份
    // 原样回填到应答的 origin 字段——这就是"这个应答是给我这次请求的"凭据。
    const std::int64_t transmitNtp = core::protocol::unixMsToNtpTimestamp(currentUnixMs());
    m_requestOriginNtp = transmitNtp;
    // 场景在发出这一刻定下来：应答回来时用它决定偏差上限。
    m_pendingMode = m_syncMode;

    const QByteArray packet = core::protocol::buildNtpRequest(transmitNtp);
    const qint64 written = udp->write(packet);
    if (written != packet.size()) {
        postMessage(_("从服务器同步时间失败，发送请求出错"));
        clearUdp();
        return;
    }
    m_timeout->start(kReplyTimeoutMs);
}

void Ntp::receive()
{
    if (!udp) {
        return;
    }
    const QByteArray reply = udp->readAll();
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, m_requestOriginNtp, currentUnixMs());

    switch (decision.verdict) {
    case core::protocol::NtpReplyVerdict::Accept:
        break;
    case core::protocol::NtpReplyVerdict::TooShort:
        postMessage(_("从服务器同步时间失败，应答长度不足"));
        break;
    case core::protocol::NtpReplyVerdict::NotServerMode:
        postMessage(_("从服务器同步时间失败，应答不是服务器发来的"));
        break;
    case core::protocol::NtpReplyVerdict::UnsupportedVersion:
        postMessage(_("从服务器同步时间失败，服务器协议版本不支持"));
        break;
    case core::protocol::NtpReplyVerdict::KissOfDeath:
        // See https://www.rfc-editor.org/rfc/rfc5905 7.4 The Kiss-o'-Death Packet
        postMessage(_("从服务器同步时间失败，服务器返回错误"));
        break;
    case core::protocol::NtpReplyVerdict::Unsynced:
        postMessage(_("从服务器同步时间失败，服务器时钟未同步"));
        break;
    case core::protocol::NtpReplyVerdict::OriginMismatch:
        postMessage(_("从服务器同步时间失败，应答与本次请求不匹配"));
        break;
    case core::protocol::NtpReplyVerdict::ZeroTransmit:
        postMessage(_("从服务器同步时间失败，应答缺少时间戳"));
        break;
    }

    if (decision.verdict == core::protocol::NtpReplyVerdict::Accept) {
        const QDateTime correctTime = QDateTime::fromMSecsSinceEpoch(decision.serverTimeMs);
        const QDateTime sysTime = QDateTime::currentDateTime();
        postMessage(_("当前系统时间: %1，服务器时间: %2").arg(sysTime.toString(_("yyyy-MM-dd hh:mm:ss.zzz")),
                                                              correctTime.toString(_("yyyy-MM-dd hh:mm:ss.zzz"))));
        emit timeToSet(correctTime, m_pendingMode);
    }
    clearUdp();
}

void Ntp::socketStateChanged(QAbstractSocket::SocketState state)
{
    qDebug() << "ntp: " << state;
    if (state == QAbstractSocket::ConnectedState) {
        send();
    }
}
