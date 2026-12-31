#ifndef SYSUTIL_H
#define SYSUTIL_H
#include <QDateTime>

namespace core {
class LogBus;
}

class SysUtil
{
public:
    SysUtil();
    ~SysUtil();
    // 平台工具只负责改系统时间：结果通过注入的日志通道上报，不认识任何界面对象。
    //
    // 返回值统一为"是否真的改了系统时钟"：Windows 的 SetLocalTime 成功返回非 0，
    // Linux 的 clock_settime 成功返回 0，失效场景：把两者的原始返回值直接透出去，
    // 调用方无法用一个统一的判断读出结果。
    static bool setSysTime(const QDateTime &curTime, core::LogBus *logBus = nullptr);
};

#endif // SYSUTIL_H
