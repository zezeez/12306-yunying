#include "net/cdn/configcoordinator.h"

#include "net/cdn/cdnproxy.h"
#include "net/cdn/cdnprobe.h"
#include "net/cdn/dns_a.h"
#include "net/cdn/iplocation.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

#include <QHostAddress>

namespace net::cdn {

ConfigCoordinator::ConfigCoordinator(core::LogBus &log, Runtime &runtime, Prober *prober,
                                     Prober *testProber, DnsResolver &dns,
                                     IpLocationResolver &ipLocation, Controller &proxy,
                                     std::function<bool()> isShutdown)
    : m_log(log)
    , m_runtime(runtime)
    , m_prober(prober)
    , m_testProber(testProber)
    , m_dns(dns)
    , m_ipLocation(ipLocation)
    , m_proxy(proxy)
    , m_isShutdown(std::move(isShutdown))
{
}

void ConfigCoordinator::finishApply(std::uint64_t serial, CdnApplyResult::Status status,
                                    const QStringList &addresses, const QString &detail)
{
    // 代次校验后取走并清空：终态恰好回传一次，后续迟到事件无处可去。
    // ProbePassed 只是中间态：保留 done 与等待代次，让代理 READY/失败观察者
    // 补报 Applied / StartFailed；否则 UI 会一直停在"等待就绪确认…"直到超时。
    if (!m_applyDone || !m_applyToken.isCurrent(serial)) {
        return;
    }
    const bool finalStatus = status != CdnApplyResult::Status::ProbePassed;
    std::function<void(const CdnApplyResult &)> done;
    if (finalStatus) {
        done = std::move(m_applyDone);
        m_applyDone = nullptr;
        m_proxyWaitSerial = 0;
    } else {
        done = m_applyDone;
    }
    done(CdnApplyResult{status, addresses, detail});
}

void ConfigCoordinator::onProxyStateChanged(bool ready, const QString &detail)
{
    // 只回应「已报 ProbePassed、正在等代理收口」的那一轮应用。done 已被
    // 终态取走（或其他轮次）时这里是空操作。
    if (!m_applyDone || m_proxyWaitSerial == 0) {
        return;
    }
    const std::uint64_t serial = m_proxyWaitSerial;
    m_proxyWaitSerial = 0;
    finishApply(serial,
                ready ? CdnApplyResult::Status::Applied
                      : CdnApplyResult::Status::StartFailed,
                m_configAddresses, detail);
}

void ConfigCoordinator::applyConfig(bool enabled, int port, const QString &ipText,
                                    std::function<void(const CdnApplyResult &)> done)
{
    // M-7：新一轮应用作废旧轮次；探测/代理失败后重试绝不因代次过期被吞。
    m_applyDone = std::move(done);
    const std::uint64_t applySerial = m_applyToken.begin();
    m_proxyWaitSerial = 0;

    // 关闭时不需要解析历史文本：避免旧配置里的无效 IP 每次启动都刷一条告警。
    cdn::Config config;
    QString parseError;
    if (enabled) {
        config = parseConfig(ipText, true, port, &parseError);
        if (!parseError.isEmpty()) {
            m_log.post(parseError);
        }
    }

    // #9 / M-05：缓存只记录「已生效配置」而非「本次请求配置」，并且只有在代理
    // 确实处于生效状态时才短路。端口框多次点应用、节点下拉框重复选中、启动恢复
    // 等路径不会重复探测重启；而探测失败、助手找不到/崩溃/被杀后再次点「应用节点」
    // 必须重新探测重启，绝不静默返回。
    const bool sameConfig = m_configInitialized && m_configEnabled == config.enabled
        && m_configPort == config.port && m_configAddresses == config.addresses;
    const bool proxyActive = !config.enabled
        || (m_proxy.isRunning() && m_runtime.enabled());
    // M-3：启用探测在途时不能短路。缓存里的「已生效配置」在探测通过前不变，
    // 于是「禁用」请求会与缓存的禁用态相同而命中短路：在途探测没被取消，
    // 探测完成后回调仍属当前代次，代理被静默启动（界面却显示已关闭）。
    if (sameConfig && proxyActive && !m_probePending) {
        // M-7：配置确实已生效，报告真实状态而非「已提交」。
        finishApply(applySerial,
                    config.enabled ? CdnApplyResult::Status::Applied
                                   : CdnApplyResult::Status::Disabled,
                    config.enabled ? m_configAddresses : QStringList(),
                    QString());
        return;
    }

    // 直连配置无需探测，可立即认定为已生效；启用配置要等探测通过后才写缓存。
    if (!config.enabled) {
        m_configInitialized = true;
        m_configEnabled = false;
        m_configPort = config.port;
        m_configAddresses.clear();
    }

    // 每次配置真正变化才作废上一轮探测：迟到的结果不能启动已经关掉的代理。
    m_generation.invalidate();
    const std::uint64_t generation = m_generation.value();
    if (m_prober) {
        m_prober->cancel();
    }
    // 探测已被取消：清标记，禁用态后续请求可正常短路。
    m_probePending = false;

    // T15：探测用独立 QSslSocket 直连，不经过代理，因此启用/改配时不再先杀旧
    // 代理再探测；探测通过后由 Controller::apply 在同端口走 stdin SET 热更新，
    // 只有端口变化才重启子进程，避免 ~1.5s 空窗中断在途抢票请求。
    // 关键：这里与探测完成回调都不得调用 QNetworkAccessManager::clearConnectionCache()。
    // 该 API 会销毁 QNAM 的内部网络线程，把此刻所有在途请求以
    // QNetworkReply::OperationCanceledError（错误 5）中断——启动期紧跟本投递之后的
    // 登录初始化请求（login.html / login/conf / leftTicketInit）就是这样被误杀，
    // 表现为日志里"CDN 代理进程已启动"之后三个 12306 请求同时 Operation canceled、
    // 紧接着"登录失败"。ProxyFactory 在每个请求发起时动态读取 Runtime，切换后
    // 新请求自然走新通道；Qt 连接缓存的键含 proxy，直连连接不会被复用到代理请求，
    // 因此无需清缓存，也绝不该用会中断在途请求的 API 来"清连接"。
    if (!config.enabled) {
        m_proxy.stop();
        // M-7：关闭与解析失败在这里区分——parseConfig 非法时 config.enabled
        // 已被置 false，但错误文本非空。
        finishApply(applySerial,
                    enabled ? CdnApplyResult::Status::ParseError
                            : CdnApplyResult::Status::Disabled,
                    QStringList(), parseError);
        return;
    }

    m_log.post(QObject::tr("正在测试 %1 个 CDN 节点（每个最长 %2 ms）...")
                   .arg(config.addresses.size()).arg(kProbeTimeoutMs));
    if (!m_prober) {
        m_configInitialized = true;
        m_configEnabled = config.enabled;
        m_configPort = config.port;
        m_configAddresses = config.addresses;
        // M-7：先挂等待标记再提交代理（同步失败可直接消费终态），再报 ProbePassed。
        m_proxyWaitSerial = applySerial;
        m_proxy.apply(config);
        finishApply(applySerial, CdnApplyResult::Status::ProbePassed,
                    config.addresses, QString());
        return;
    }

    m_probePending = true;
    m_prober->start(config.addresses, [this, generation, applySerial, config](const QStringList &available) {
        if (!m_generation.isCurrent(generation) || (m_isShutdown && m_isShutdown())) {
            return;
        }
        m_probePending = false;
        cdn::Config tested = config;
        tested.addresses = available;
        if (available.isEmpty()) {
            tested.enabled = false;
            // 探测失败不能把请求配置写进缓存，否则网络恢复后重试会被短路吞掉。
            m_configInitialized = false;
            m_log.post(QObject::tr("没有可用的 CDN 节点，请求保持直连"));
            // M-7：探测失败是真实终态，回传给设置页而不是只写日志。
            finishApply(applySerial, CdnApplyResult::Status::ProbeFailed,
                        QStringList(), QString());
        } else {
            // 探测通过并即将提交给 Controller，才把这份配置记为已生效。
            // Controller 若随后启动失败，其 runtime 仍为 false，下次 apply 不会短路。
            m_configInitialized = true;
            m_configEnabled = true;
            m_configPort = tested.port;
            m_configAddresses = available;
            m_log.post(QObject::tr("CDN 节点测试通过：启用 %1 个可用节点")
                           .arg(available.size()));
        }
        if (!available.isEmpty()) {
            // M-7：先挂等待标记再提交代理——若代理同步失败（如助手不存在），
            // StartFailed 立即消费本轮终态；否则 ProbePassed 先报，等 READY
            // 或失败观察者补报 Applied / StartFailed。
            m_proxyWaitSerial = applySerial;
        }
        m_proxy.apply(tested);
        if (!available.isEmpty()) {
            finishApply(applySerial, CdnApplyResult::Status::ProbePassed,
                        available, QString());
        }
        // 不在这里清连接缓存：clearConnectionCache() 会销毁 QNAM 内部网络线程，
        // 中断此刻所有在途请求。ProxyFactory 按请求动态查询 Runtime，新请求
        // 自然走代理，无需（也不能）在这里清缓存。
    });
}

void ConfigCoordinator::testNodes(const QString &ipText,
                                  std::function<void(QStringList, QStringList)> done)
{
    if (!done) {
        return;
    }

    // M-7：逐行解析——非法行只跳过该行并计入「已忽略」，不再整体失败。
    QStringList candidates;
    QStringList ignored;
    const QStringList lines = ipText.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        QString text = raw.trimmed();
        const int comment = text.indexOf('#');
        if (comment >= 0) {
            text = text.left(comment).trimmed();
        }
        if (text.isEmpty()) {
            continue;
        }
        QHostAddress address;
        if (!address.setAddress(text) || address.isNull() || address.isLoopback()
            || address.isMulticast() || address.isBroadcast()
            || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6) {
            ignored.append(text);
            continue;
        }
        const QString canonical = address.toString();
        if (!candidates.contains(canonical)) {
            candidates.append(canonical);
        }
    }
    if (candidates.isEmpty()) {
        if (!ignored.isEmpty()) {
            m_log.post(QStringLiteral("没有可测试的 IP：%1 行地址格式非法（%2）")
                           .arg(ignored.size()).arg(ignored.join(QStringLiteral("、"))));
        }
        done(QStringList(), ignored);
        return;
    }
    if (!ignored.isEmpty()) {
        m_log.post(QStringLiteral("已忽略 %1 行非法地址：%2")
                       .arg(ignored.size()).arg(ignored.join(QStringLiteral("、"))));
    }
    if (!m_testProber) {
        done(QStringList(), candidates);
        return;
    }

    m_testProber->start(candidates, [candidates, ignored, done](const QStringList &available) {
        QStringList rejected = ignored;
        for (const QString &address : candidates) {
            if (!available.contains(address)) {
                rejected.append(address);
            }
        }
        done(available, rejected);
    });
}

void ConfigCoordinator::cancelTests()
{
    if (m_testProber) {
        m_testProber->cancel();
    }
}

void ConfigCoordinator::resolveAddresses(std::function<void(QStringList)> done,
                                         const CdnDnsQuery &query)
{
    if (!done) {
        return;
    }
    m_dns.start(std::move(done), query);
}

void ConfigCoordinator::cancelDnsResolve()
{
    m_dns.cancel();
}

void ConfigCoordinator::resolveIpLocations(
    const QStringList &ips, std::function<void(const QMap<QString, QString> &)> done)
{
    if (!done) {
        return;
    }
    m_ipLocation.start(ips, std::move(done));
}

void ConfigCoordinator::cancelIpLocationResolve()
{
    m_ipLocation.cancel();
}

void ConfigCoordinator::cancelAll()
{
    m_generation.invalidate();
    m_applyToken.invalidate();
    m_applyDone = nullptr;
    m_proxyWaitSerial = 0;
    m_probePending = false;
    if (m_prober) {
        m_prober->cancel();
    }
    if (m_testProber) {
        m_testProber->cancel();
    }
    m_dns.cancel();
    m_ipLocation.cancel();
    m_proxy.stop();
}

void ConfigCoordinator::setProbeForTest(CdnProbeHook probe, QObject *parent)
{
    // 由调用方（NetworkStack）以自身为父创建探测器；parent 生命周期长于本协调器，
    // 协调器只持有非拥有指针，析构前 cancelAll() 会取消在途探测。
    m_prober = new Prober(&m_log, std::move(probe), kProbeTimeoutMs, parent);
}

} // namespace net::cdn
