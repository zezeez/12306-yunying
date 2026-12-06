#ifndef NTP_H
#define NTP_H

#include <QDateTime>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>

#include <cstdint>

#include "core/domain/clock_skew.h"
#include "core/log/log_bus.h"

#define NTPPORT 123

// NTP 客户端。
//
// 这里只做"发一个请求、收一个应答、把应答交给上层判定"三件事：
//   * 报文格式与应答校验都在 core::protocol（可单测）；
//   * 系统时钟的写入不在这里——只有 app::SystemClock 能写，且写前必过
//     core::evaluateClockSkew 的偏差上限；
//   * 用的是 connectToHost 的连接式 UDP：内核只接受来自该对端的包，
//     攻击者无法把别的地址的应答塞进来。
class Ntp : public QObject
{
    Q_OBJECT
public:
    Ntp(QObject *parent = nullptr);
    ~Ntp() override;
    void setupUdp();
    void clearUdp();
    QString server();
    void send();
    void receive();
    void syncTime(const QString &server);
    void socketStateChanged(QAbstractSocket::SocketState state);

    // 日志进共享通道（core::LogBus），「要设置系统时间」仍由宿主处理。
    void setLogBus(core::LogBus *bus);

    // 本次请求的同步场景：自动（开机触发）还是手动（用户点的）。
    // 场景决定偏差上限——自动路径的回拨窗口比手动路径小得多。
    void setSyncMode(core::ClockSyncMode mode) { m_syncMode = mode; }

signals:
    // 应答通过校验后发出：服务端时间 + 本次请求的场景。
    void timeToSet(const QDateTime &correctTime, core::ClockSyncMode mode);

private:
    void postMessage(const QString &message);

    core::LogBus *m_logBus = nullptr;
    QString serverV4;
    // 本次请求发出时的发送时刻（NTP 单位）；服务端必须原样回填到 origin。
    std::int64_t m_requestOriginNtp = 0;
    // 场景在"发请求那一刻"绑定下来：即使期间用户改了模式，本次应答也按原场景判定。
    core::ClockSyncMode m_syncMode = core::ClockSyncMode::Automatic;
    core::ClockSyncMode m_pendingMode = core::ClockSyncMode::Automatic;
    QUdpSocket *udp = nullptr;
    QTimer *m_timeout = nullptr;
};
#endif // NTP_H
