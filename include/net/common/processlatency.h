#ifndef NET_COMMON_PROCESSLATENCY_H
#define NET_COMMON_PROCESSLATENCY_H

#include "core/log/log_bus.h"

#include <QObject>
#include <QString>

#include <chrono>
#include <utility>

namespace net {

// 处理耗时告警（评审 A5）：对被守卫的同步处理段计时，超过阈值就经
// core::LogBus 打一条告警。当前只对 Analyse（analyzeBatch）挂钩，不影响
// 回包解析、选行或候补流程的其他步骤。
//
// 用法：在处理段开头构造一个守卫，析构时自动判定并告警。
//
//     ProcessLatencyGuard guard(logBus(), QStringLiteral("Analyse(analyzeBatch)"));
//     ... analyzeBatch() ...
//
// 契约：
//   * 只测量墙钟耗时（steady_clock），不做统计聚合、不产生额外线程；
//   * 阈值默认 10ms，可由构造参数覆盖（测试用 0ms 强制触发）；
//   * 不超阈值不产生任何日志，避免高频回包刷屏；
//   * 告警文案固定含流程名与毫秒数，便于检索与门禁核对。
class ProcessLatencyGuard
{
public:
    using Clock = std::chrono::steady_clock;
    using Threshold = std::chrono::milliseconds;

    ProcessLatencyGuard(core::LogBus &log, QString label,
                        Threshold threshold = Threshold(10))
        : m_log(log),
          m_label(std::move(label)),
          m_threshold(threshold),
          m_start(Clock::now())
    {
    }

    ~ProcessLatencyGuard()
    {
        const auto elapsed = std::chrono::duration_cast<Threshold>(Clock::now() - m_start);
        if (elapsed >= m_threshold) {
            m_log.post(QStringLiteral("%1 处理耗时 %2ms，超过告警阈值 %3ms")
                           .arg(m_label)
                           .arg(elapsed.count())
                           .arg(m_threshold.count()));
        }
    }

    ProcessLatencyGuard(const ProcessLatencyGuard &) = delete;
    ProcessLatencyGuard &operator=(const ProcessLatencyGuard &) = delete;

private:
    core::LogBus &m_log;
    QString m_label;
    Threshold m_threshold;
    Clock::time_point m_start;
};

} // namespace net

#endif // NET_COMMON_PROCESSLATENCY_H
