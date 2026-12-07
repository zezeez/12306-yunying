#include "core/domain/time_window.h"

#include <algorithm>

namespace core {
namespace {

int clampHour(int value)
{
    return std::clamp(value, 0, 23);
}

int clampMinute(int value)
{
    return std::clamp(value, 0, 59);
}

int minutesOf(int hour, int minute)
{
    return hour * 60 + minute;
}

} // namespace

TimeWindow normalizeTimeWindow(int beginHour, int beginMinute,
                               int endHour, int endMinute)
{
    TimeWindow result;
    result.beginHour = clampHour(beginHour);
    result.beginMinute = clampMinute(beginMinute);
    result.endHour = clampHour(endHour);
    result.endMinute = clampMinute(endMinute);

    // 只有“结束小时 < 开始小时”才是跨日。同一小时里终点分钟小于起点分钟是
    // 退化区间（历史实现也判为永不命中），不能误判成跨日。
    result.crossesMidnight = result.endHour < result.beginHour;
    return result;
}

QTime beginTimeOf(const TimeWindow &window)
{
    return QTime(window.beginHour, window.beginMinute);
}

QTime endTimeOf(const TimeWindow &window)
{
    return QTime(window.endHour, window.endMinute);
}

bool timeInWindow(const TimeWindow &window, int hour, int minute)
{
    const int at = minutesOf(hour, minute);
    const int begin = minutesOf(window.beginHour, window.beginMinute);
    const int end = minutesOf(window.endHour, window.endMinute);
    if (window.crossesMidnight) {
        return at >= begin || at <= end;
    }
    return at >= begin && at <= end;
}

int nextHour(int hour)
{
    return (clampHour(hour) + 1) % 24;
}

int previousHour(int hour)
{
    return (clampHour(hour) + 23) % 24;
}

} // namespace core
