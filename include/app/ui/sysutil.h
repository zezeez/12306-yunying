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
    static int setSysTime(const QDateTime &curTime, core::LogBus *logBus = nullptr);
};

#endif // SYSUTIL_H
