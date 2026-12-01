#ifndef NET_PROTOCOLCLIENT_H
#define NET_PROTOCOLCLIENT_H

#include "core/log/log_bus.h"
#include "net/netevents.h"
#include "net/nettypes.h"

#include <QString>

class HttpTransport;

namespace net {

// 协议域类共享的三件基础设施：事件总线、日志总线、传输层。
//
// 它们本来就是三个独立对象（NetEvents / core::LogBus / HttpTransport），只是过去
// 都从 `NetHelper &owner` 上借。九成的 `owner.xxx()` 调用只是"打日志、发请求、
// 发信号"，用一个只含这三样的基类收口，既不引入第二层上帝对象，也让每个域类
// 的依赖在构造函数签名上直接可见。
class EventClient
{
public:
    EventClient(NetEvents &events, core::LogBus &log)
        : m_events(events), m_log(log)
    {
    }
    virtual ~EventClient() = default;

    EventClient(const EventClient &) = delete;
    EventClient &operator=(const EventClient &) = delete;

protected:
    NetEvents &events() const { return m_events; }
    void logMessage(const QString &message) { m_log.post(message); }
    void netStatInc(NETHELPERSTAT stat) { m_events.inc(stat); }

private:
    NetEvents &m_events;
    core::LogBus &m_log;
};

// 需要发请求的域类再叠加传输层依赖。
class ProtocolClient : public EventClient
{
public:
    ProtocolClient(HttpTransport &http, NetEvents &events, core::LogBus &log)
        : EventClient(events, log), m_http(http)
    {
    }

protected:
    HttpTransport &http() const { return m_http; }

private:
    HttpTransport &m_http;
};

} // namespace net

#endif // NET_PROTOCOLCLIENT_H
