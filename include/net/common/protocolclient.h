#ifndef NET_PROTOCOLCLIENT_H
#define NET_PROTOCOLCLIENT_H

#include "core/log/log_bus.h"
#include "net/common/netmetrics.h"
#include "net/common/nettypes.h"

#include <QString>

class HttpTransport;

namespace net {

// 协议域类共享的三件基础设施：指标、日志总线、传输层。
//
// 它们本来就是三个独立对象（NetMetrics / core::LogBus / HttpTransport），只是过去
// 都从 `NetHelper &owner` 上借。九成的 `owner.xxx()` 调用只是"打日志、发请求、
// 记指标"，用一个只含这三样的基类收口，既不引入第二层上帝对象，也让每个域类
// 的依赖在构造函数签名上直接可见。
//
// 网络→界面的事实事件不再走这里：每个域只 emit 自己 I*Service 上的信号。
class EventClient
{
public:
    EventClient(NetMetrics &metrics, core::LogBus &log)
        : m_metrics(metrics), m_log(log)
    {
    }
    virtual ~EventClient() = default;

    EventClient(const EventClient &) = delete;
    EventClient &operator=(const EventClient &) = delete;

protected:
    NetMetrics &metrics() const { return m_metrics; }
    void logMessage(const QString &message) { m_log.post(message); }
    void netStatInc(NETHELPERSTAT stat) { m_metrics.inc(stat); }

private:
    NetMetrics &m_metrics;
    core::LogBus &m_log;
};

// 需要发请求的域类再叠加传输层依赖。
class ProtocolClient : public EventClient
{
public:
    ProtocolClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log)
        : EventClient(metrics, log), m_http(http)
    {
    }

protected:
    HttpTransport &http() const { return m_http; }

private:
    HttpTransport &m_http;
};

} // namespace net

#endif // NET_PROTOCOLCLIENT_H
