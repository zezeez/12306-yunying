#ifndef APP_SERVICES_SYSTEMCLOCK_H
#define APP_SERVICES_SYSTEMCLOCK_H

#include <QDateTime>
#include <QObject>

#include "core/domain/clock_skew.h"

namespace core {
class LogBus;
}

namespace app {

// 系统时钟写入的唯一入口。
//
// 以前"NTP 应答 → 直接改系统时钟"是 mainwindow 里一行 lambda：Ntp 发一个
// timeToSet 信号，收到就调 SysUtil::setSysTime。中间没有任何判定——
// 未认证的 UDP 应答可以直接改系统时钟，往回拨能让过期证书重新有效。
//
// 现在改钟必须经过这里：
//   * 偏差先过 core::evaluateClockSkew()（噪声不动、超限拒绝）；
//   * 每次判定都写一条审计日志（改了/没改/为什么拒绝）；
//   * 只有结论是 Accept 才真正写系统时钟。
//
// 审计日志走 core::LogBus，与 net 层、应用层共用同一条日志通道。
class SystemClock : public QObject
{
    Q_OBJECT
public:
    explicit SystemClock(core::LogBus *logBus, QObject *parent = nullptr);
    ~SystemClock() override;

    // 处理一次服务端时间。返回是否真的改了系统时钟。
    //
    // mode 决定偏差上限：自动同步的回拨窗口比手动同步小得多。
    bool applyServerTime(const QDateTime &serverTime, core::ClockSyncMode mode);

private:
    void log(const QString &message);

    core::LogBus *m_logBus = nullptr;
};

} // namespace app

#endif // APP_SERVICES_SYSTEMCLOCK_H
