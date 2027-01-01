#ifndef NET_CDN_CONFIGCOORDINATOR_H
#define NET_CDN_CONFIGCOORDINATOR_H

#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

#include "core/flow/request_token.h"
#include "net/contracts/cdn_apply_result.h"
#include "net/contracts/cdn_dns_regions.h"
#include "net/cdn/cdnprobe.h"

class QHostAddress;

namespace core { class LogBus; }

namespace net {
namespace cdn {

class Controller;
class DnsResolver;
class IpLocationResolver;
class Prober;
class Runtime;

// CDN 配置应用协调器：只依赖 CDN runtime、prober、proxy、DNS/位置解析器与
// 日志总线，完整持有「代次 → 探测等待 → 代理状态 → 完成回调」状态机。
//
// 从 NetworkStack 拆出的理由：组合根只负责装配与连接信号，不应承担一个带并发
// 时序的业务流程；协调器随 NetworkStack 在同一网络线程构造/析构，所有入口与
// 回调都在网络线程执行，析构前由 cancelAll 作废在途代次并取消探测。
class ConfigCoordinator
{
public:
    using CdnProbeHook = std::function<void(const QString &, int,
                                            const std::function<void(bool)> &)>;

    ConfigCoordinator(core::LogBus &log, Runtime &runtime, Prober *prober,
                      Prober *testProber, DnsResolver &dns,
                      IpLocationResolver &ipLocation, Controller &proxy,
                      std::function<bool()> isShutdown);

    void applyConfig(bool enabled, int port, const QString &ipText,
                     std::function<void(const CdnApplyResult &)> done);
    void testNodes(const QString &ipText,
                   const std::function<void(QStringList, QStringList)> &done);
    void cancelTests();
    void resolveAddresses(std::function<void(QStringList)> done,
                          const CdnDnsQuery &query = {});
    void cancelDnsResolve();
    void resolveIpLocations(const QStringList &ips,
                            std::function<void(const QMap<QString, QString> &)> done);
    void cancelIpLocationResolve();

    // Controller 生命周期观察者：READY → Applied，失败 → StartFailed。
    void onProxyStateChanged(bool ready, const QString &detail);
    // 关停时作废全部在途代次与探测，确保迟到回调不再拉起代理或发终态。
    void cancelAll();
    // 单测专用：替换配置探测器。
    void setProbeForTest(CdnProbeHook probe, QObject *parent);

private:
    void finishApply(std::uint64_t serial, CdnApplyResult::Status status,
                     const QStringList &addresses, const QString &detail);

    core::LogBus &m_log;
    Runtime &m_runtime;
    Prober *m_prober;
    Prober *m_testProber;
    DnsResolver &m_dns;
    IpLocationResolver &m_ipLocation;
    Controller &m_proxy;
    std::function<bool()> m_isShutdown;

    core::flow::RoundToken m_generation;
    // 上一轮探测通过且已提交给代理的归一化 CDN 配置。
    bool m_configInitialized = false;
    bool m_configEnabled = false;
    quint16 m_configPort = 0;
    QStringList m_configAddresses;
    // 启用探测在途标记：禁用请求不得因「缓存里本来就是禁用态」而短路。
    bool m_probePending = false;
    // 配置应用结果回传：m_applyToken 作废旧应用轮次；done 恰好消费一次。
    // m_proxyWaitSerial 非 0 表示本轮已报 ProbePassed、还在等代理 READY/失败。
    std::function<void(const CdnApplyResult &)> m_applyDone;
    core::flow::RoundToken m_applyToken;
    std::uint64_t m_proxyWaitSerial = 0;
};

} // namespace cdn
} // namespace net

#endif // NET_CDN_CONFIGCOORDINATOR_H
