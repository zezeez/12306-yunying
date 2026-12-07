#ifndef CORE_DOMAIN_TIME_WINDOW_H
#define CORE_DOMAIN_TIME_WINDOW_H

#include <QTime>

namespace core {

// 一趟车出发时间的过滤区间。endHour 永远是 0..23：跨日由 crossesMidnight
// 表达，不再把 24 写进配置（QTime(24, x) 是无效时间，界面会显示空值）。
struct TimeWindow
{
    int beginHour = 8;
    int beginMinute = 0;
    int endHour = 12;
    int endMinute = 0;
    bool crossesMidnight = false;
};

// 把任意来源（配置、控件、旧版本脏值）的四个整数夹回合法区间。
// end <= begin 视为跨日区间，例如 23:00 → 01:00。
TimeWindow normalizeTimeWindow(int beginHour, int beginMinute,
                               int endHour, int endMinute);

// 总是返回有效的 QTime（小时 0..23），供控件显示。
QTime beginTimeOf(const TimeWindow &window);
QTime endTimeOf(const TimeWindow &window);

// 时刻是否落在区间内；跨日区间按 [begin, 24:00) ∪ [00:00, end] 判断。
bool timeInWindow(const TimeWindow &window, int hour, int minute);

// 界面增加/减少一小时时用它们取邻居，24 点回绕到 0 点，不会产生无效 QTime。
int nextHour(int hour);
int previousHour(int hour);

} // namespace core

#endif // CORE_DOMAIN_TIME_WINDOW_H
