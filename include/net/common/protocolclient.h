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
    void logMessage(const QString &message, int level = core::LogBus::LevelInfo) const { m_log.post(message, level); }
    core::LogBus &logBus() const { return m_log; }
    void netStatInc(NETHELPERSTAT stat) { m_metrics.inc(stat); }

private:
    NetMetrics &m_metrics;
    core::LogBus &m_log;
};

// A4：网络域唯一的运行时线程守卫实现。ProtocolClient 派生类、OrderFlowService
// 门面与 HttpTransport 全部委托到这里，不再各自复制一份比较/断言/日志代码。
// context 必须是属于网络线程的对象；HttpTransport 不是 QObject，用线程锚成员。
// F36：把线程判定与日志/断言副作用拆开。纯谓词和拒绝决策在 debug/release
// 两种构建下都能被测试安全调用；只有 Q_ASSERT_X 终止进程的行为仍只允许在
// release 用例里通过 HttpTransport::send 的完整路径验证。
inline bool isOnNetworkThread(const QObject *context)
{
    return context != nullptr && QThread::currentThread() == context->thread();
}

// 返回是否允许继续；跨线程调用只在此处记日志并给出 false，不做断言。
// requireNetworkThread() 在 false 分支额外触发 debug 断言。
inline bool allowedOnNetworkThread(const QObject *context, const char *entry,
                                   const char *className, core::LogBus &log)
{
    if (isOnNetworkThread(context)) {
        return true;
    }
    log.post(QStringLiteral("%1 入口 %2 被跨线程调用，已拒绝")
                 .arg(QString::fromLatin1(className), QString::fromLatin1(entry)));
    return false;
}

inline bool requireNetworkThread(const QObject *context, const char *entry,
                                 const char *className, core::LogBus &log)
{
    if (allowedOnNetworkThread(context, entry, className, log)) {
        return true;
    }
    Q_ASSERT_X(false, entry, "网络域命令必须经 NetworkExecutor::post() 投递到网络线程");
    return false;
}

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
        return net::requireNetworkThread(context, entry, className, logBus());
    }

    // 网络域读配置一律走这里。provider 由组合根（app/main.cpp）注入。
    // 评审 7：缺失 provider 或 provider 给出空快照都是装配错误，必须当场失败
    // （qFatal 在 release 也生效），不再静默回落到默认 ConfigData——那会让
    // "空日期/空站点码/默认开关"的请求悄悄发出去，排查成本极高。测试要显式
    // 注入一份快照，而不是依赖这个曾经隐式存在的兜底。
    ConfigSnapshot configSnapshot() const
    {
        if (!m_configProvider) {
            qFatal("ProtocolClient::configSnapshot(): no config provider injected; "
                   "the composition root must supply one before any network command runs");
        }
        ConfigSnapshot snapshot = m_configProvider();
        if (!snapshot) {
            qFatal("ProtocolClient::configSnapshot(): config provider returned a null snapshot; "
                   "refusing to run a command with an empty configuration");
        }
        return snapshot;
    }

private:
    HttpTransport &m_http;
    std::function<ConfigSnapshot()> m_configProvider;
};

} // namespace net

#endif // NET_PROTOCOLCLIENT_H
