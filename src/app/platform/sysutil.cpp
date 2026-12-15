#include "app/platform/sysutil.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"
#include <QDateTime>
#if defined(Q_OS_LINUX)
#include <sys/time.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#elif defined(Q_OS_WIN)
#include <windows.h>
#endif


namespace {

void reportTimeResult(core::LogBus *logBus, const QString &message)
{
    if (logBus) {
        logBus->post(message);
    }
}

}

SysUtil::SysUtil()
{

}

SysUtil::~SysUtil()
{

}

bool SysUtil::setSysTime(const QDateTime &newTime, core::LogBus *logBus)
{
#if defined(Q_OS_WIN)
    SYSTEMTIME st;

    GetSystemTime(&st);
    st.wYear = newTime.date().year();
    st.wMonth = newTime.date().month();
    st.wDay = newTime.date().day();

    st.wHour = newTime.time().hour();
    st.wMinute = newTime.time().minute();
    st.wSecond = newTime.time().second();
    st.wMilliseconds = newTime.time().msec();
    // SetLocalTime 成功返回非 0。
    if (SetLocalTime(&st) == 0) {
        // 失败原因（错误码）也要走日志总线：用户看到的是"改钟失败"，
        // 但"为什么失败"（权限不足 / 系统拒绝）只在日志里才查得到。
        reportTimeResult(logBus, _("更新系统时间失败，可能是没有足够的权限"));
        return false;
    }
    return true;
#else
    // N82：newTime 的 date()/time() 字段是本地墙钟。旧实现把它们塞进 std::tm
    // 再强制 tm_isdst=0 用 mktime 解释，夏令时期间会把 epoch 拨快/拨慢 1 小时。
    // 直接让 Qt 按本地时区换算成 UTC epoch，彻底绕开 mktime 的 DST 判定。
    const qint64 epochSec = newTime.toUTC().toSecsSinceEpoch();

    // 设置系统时间
    struct timespec ts;
    ts.tv_sec = static_cast<time_t>(epochSec);
    // N82：msec() 是 0..999 的毫秒，换成纳秒要乘 1e6；旧的 / 1e6 是整数除法恒为 0，
    // 毫秒精度被整个丢掉。
    ts.tv_nsec = static_cast<long>(newTime.time().msec()) * 1000000L;

    // clock_settime 成功返回 0。
    if (clock_settime(CLOCK_REALTIME, &ts) < 0) {
        if (errno == EPERM) {
            reportTimeResult(logBus, _("更新系统时间失败，原因：没有足够的权限"));
        } else if (errno == EINVAL) {
            reportTimeResult(logBus, _("更新系统时间失败，原因：参数错误"));
        } else {
            reportTimeResult(logBus, _("更新系统时间失败，原因：") + strerror(errno));
        }
        return false;
    }
    return true;
#endif
}
