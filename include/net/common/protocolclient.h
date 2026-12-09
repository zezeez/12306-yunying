#ifndef NET_PROTOCOLCLIENT_H
#define NET_PROTOCOLCLIENT_H

#include "core/config/configdata.h"
#include "core/log/log_bus.h"
#include "net/common/netmetrics.h"
#include "net/common/nettypes.h"

#include <QObject>
#include <QThread>
#include <QString>
#include <QtGlobal>
#include <functional>
#include <memory>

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
    // 逻辑 const：m_log 是引用成员，写日志不改变本对象状态；
    // 线程护栏等 const 方法也需要记录拒绝调用。
    void logMessage(const QString &message) const { m_log.post(message); }
    void netStatInc(NETHELPERSTAT stat) { m_metrics.inc(stat); }

private:
    NetMetrics &m_metrics;
    core::LogBus &m_log;
};

// 需要发请求的域类再叠加传输层依赖。
class ProtocolClient : public EventClient
{
public:
    using ConfigSnapshot = std::shared_ptr<const ConfigData>;

    ProtocolClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log)
        : EventClient(metrics, log), m_http(http)
    {
    }

    // 组合根注入"取当前已发布配置快照"的回调（M2）：net 域不再直读
    // AppConfig 全局单例，脱离单例也能测试。必须在进入网络线程前设好。
    void setConfigProvider(std::function<ConfigSnapshot()> provider)
    {
        m_configProvider = std::move(provider);
    }

protected:
    HttpTransport &http() const { return m_http; }

    // A6/T11：网络线程契约的统一守卫。派生类用「自身 QObject + 入口名」委托到这里，
    // debug 断言当场暴露误用，release 记日志并拒绝执行（避免跨线程碰 QNAM/handler 表）。
    // context 必须是派生类自己的 QObject（I*Service 基类），thread() 即其所属线程。
    bool requireNetworkThread(const QObject *context, const char *entry,
                              const char *className) const
    {
        if (QThread::currentThread() == context->thread()) {
            return true;
        }
        Q_ASSERT_X(false, entry, "网络域命令必须经 NetworkExecutor::post() 投递到网络线程");
        logMessage(QStringLiteral("%1 入口 %2 被跨线程调用，已拒绝")
                       .arg(QString::fromLatin1(className), QString::fromLatin1(entry)));
        return false;
    }

    // 网络域读配置一律走这里。未注入 provider 时返回一份默认 ConfigData
    // （测试夹具路径），保证调用方不必判空；组合根一定会注入真实快照。
    ConfigSnapshot configSnapshot() const
    {
        if (m_configProvider) {
            auto snapshot = m_configProvider();
            if (snapshot) {
                return snapshot;
            }
        }
        static const ConfigSnapshot defaults = std::make_shared<const ConfigData>();
        return defaults;
    }

private:
    HttpTransport &m_http;
    std::function<ConfigSnapshot()> m_configProvider;
};

} // namespace net

#endif // NET_PROTOCOLCLIENT_H
