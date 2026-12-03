#include "app/platform/sysutil.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"
#include <QDateTime>
#if defined(Q_OS_LINUX)
#include <sys/time.h>
#include <unistd.h>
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

int SysUtil::setSysTime(const QDateTime &newTime, core::LogBus *logBus)
{
    int ret = 0;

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
    ret = SetLocalTime(&st);
    if (ret == 0) {
        qDebug() << "set systime error: " << GetLastError();
        reportTimeResult(logBus, "更新系统时间失败，可能是没有足够的权限");
    } else {
        reportTimeResult(logBus, "更新系统时间成功");
    }
#else
    std::tm time_tm = { };
    time_tm.tm_year = newTime.date().year() - 1900;  // 年份从1900开始
    time_tm.tm_mon = newTime.date().month() - 1;     // 月份从0开始（0-11）
    time_tm.tm_mday = newTime.date().day();          // 日期从1开始
    time_tm.tm_hour = newTime.time().hour();         // 0-23小时
    time_tm.tm_min = newTime.time().minute();        // 分钟0-59
    time_tm.tm_sec = newTime.time().second();        // 秒数0-59
    time_tm.tm_isdst = 0;                            // 不是夏令时

    // 将tm结构转换为time_t
    time_t now = mktime(&time_tm);

    // 设置系统时间
    struct timespec ts;
    ts.tv_sec = now;
    ts.tv_nsec = newTime.time().msec() / 1e6;

    ret = clock_settime(CLOCK_REALTIME, &ts);
    if (ret < 0) {
        if (errno == EPERM) {
            reportTimeResult(logBus, _("更新系统时间失败，原因：没有足够的权限"));
        } else if (errno == EINVAL) {
            reportTimeResult(logBus, _("更新系统时间失败，原因：参数错误"));
        } else {
            reportTimeResult(logBus, _("更新系统时间失败，原因：") + strerror(errno));
        }
    } else {
        reportTimeResult(logBus, "更新系统时间成功");
    }
#endif
    return ret;
}
