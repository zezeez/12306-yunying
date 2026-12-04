#include "app/services/systemclock.h"

#include "app/platform/sysutil.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

#include <QDateTime>

namespace app {

namespace {

// 偏差用秒表述（保留三位小数），比毫秒更容易读懂"快了 3 秒"还是"快了 3 天"。
QString formatDelta(std::int64_t deltaMs)
{
    return QString::number(static_cast<double>(deltaMs) / 1000.0, 'f', 3);
}

} // namespace

SystemClock::SystemClock(core::LogBus *logBus, QObject *parent)
    : QObject(parent)
    , m_logBus(logBus)
{
}

SystemClock::~SystemClock() = default;

void SystemClock::log(const QString &message)
{
    if (m_logBus) {
        m_logBus->post(message);
    }
}

bool SystemClock::applyServerTime(const QDateTime &serverTime, core::ClockSyncMode mode)
{
    if (!serverTime.isValid()) {
        log(_("同步时间失败：服务器返回的时间无效"));
        return false;
    }

    // 两侧都用 Unix 毫秒（UTC），与时区无关：偏差才是策略要看的量。
    const std::int64_t localMs = QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();
    const std::int64_t serverMs = serverTime.toMSecsSinceEpoch();
    const core::ClockSkewDecision decision = core::evaluateClockSkew(localMs, serverMs, mode);

    switch (decision.verdict) {
    case core::ClockSkewVerdict::Ignore:
        log(_("服务器时间与本机相差 %1 秒，在可忽略范围内，未调整系统时间")
                .arg(formatDelta(decision.deltaMs)));
        return false;
    case core::ClockSkewVerdict::Refuse:
        if (decision.reason == core::ClockSkewReason::ForwardTooLarge) {
            log(_("服务器时间比本机快 %1 秒，超出可信范围，已拒绝调整系统时间")
                    .arg(formatDelta(decision.deltaMs)));
        } else {
            log(_("服务器时间比本机慢 %1 秒，超出可信范围，已拒绝调整系统时间")
                    .arg(formatDelta(-decision.deltaMs)));
        }
        return false;
    case core::ClockSkewVerdict::Accept:
        break;
    }

    // 只有过了偏差上限才真的写时钟。写入失败的具体原因由平台层补充说明。
    const bool applied = SysUtil::setSysTime(serverTime, m_logBus);
    if (applied) {
        log(_("系统时间已按服务器时间校准，偏差 %1 秒").arg(formatDelta(decision.deltaMs)));
    }
    return applied;
}

} // namespace app
