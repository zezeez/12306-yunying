#include "app/controllers/cdnsettingscontroller.h"

#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "net/contracts/cdn_dns_regions.h"

#include <QCoreApplication>
#include <QMetaObject>

namespace app {

CdnSettingsController::CdnSettingsController(core::ConfigService *config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
}

CdnSettingsController::~CdnSettingsController()
{
    // 先置存活令牌 false：界面线程里后续执行的排回回调据此判活并跳过。
    // 析构与这些回调都在界面线程，store 与它们的 load 串行，不存在竞态窗口。
    m_alive->store(false, std::memory_order_release);
    // A4/T1：控制器析构时先清掉网络侧在途探测回调。它经 executor 投递，
    // 与随后 main() 里的 delete stack 在同一网络线程按 FIFO 执行，先取消回调、
    // 再销毁网络栈——不再依赖 NetworkStack 那个太晚的 cancel。
    cancelTest();
    // 析构期只做取消与作废，不 emit dnsCancelled()：此时 QObject 基类析构
    // 尚未运行，连接到主窗口的槽仍有效，发信号会重入已部分析构的界面逻辑。
    cancelDnsWithoutSignal();
    // M-7：作废在途应用代次，迟到的应用终态不再发往已析构的控制器。
    m_apply.invalidate();
}

void CdnSettingsController::setConfigApplier(ConfigApplier applier)
{
    m_configApplier = std::move(applier);
}

void CdnSettingsController::setTester(Tester tester)
{
    m_tester = std::move(tester);
}

void CdnSettingsController::setTestCanceller(TestCanceller canceller)
{
    m_testCanceller = std::move(canceller);
}

void CdnSettingsController::setDnsResolver(DnsResolver resolver)
{
    m_dnsResolver = std::move(resolver);
}

void CdnSettingsController::setDnsCanceller(DnsCanceller canceller)
{
    m_dnsCanceller = std::move(canceller);
}

void CdnSettingsController::setIpLocationResolver(IpLocationResolver resolver)
{
    m_ipLocationResolver = std::move(resolver);
}

void CdnSettingsController::setIpLocationCanceller(IpLocationCanceller canceller)
{
    m_ipLocationCanceller = std::move(canceller);
}

void CdnSettingsController::applyConfig()
{
    if (!m_configApplier || m_config == nullptr) {
        return;
    }
    const bool enabled = m_config->value(core::kCdnProxyEnabled, false).toBool();
    const int port = m_config->value(core::kCdnProxyPort, 8899).toInt();
    // 真正投递给 cdnproxy 的只有下拉单选框当前选中的那一个 IP（见设置页
    // 对 kCdnProxySelectedIp 的写入）；编辑框只保留给「测试节点」手动输入。
    const QString selectedIp = m_config->value(core::kCdnProxySelectedIp, QString()).toString();
    // M-7：冻结本次应用代次。done 在网络线程触发，可能晚于窗口/控制器析构：
    // 用存活令牌判活 + 应用代次校验（均与析构串行或在界面线程执行），旧应用
    // 的迟到终态不得覆盖新一轮结果。终态恰好回传一次（ProbePassed 之后由
    // 代理 READY/失败观察者补报 Applied/StartFailed）。
    const quint64 serial = m_apply.begin();
    const std::shared_ptr<std::atomic<bool>> alive = m_alive;
    m_configApplier(enabled, port, selectedIp,
                    [this, alive, serial](const net::CdnApplyResult &result) {
        QMetaObject::invokeMethod(
            qApp,
            [this, alive, serial, result]() {
                if (!alive->load(std::memory_order_acquire) || !m_apply.isCurrent(serial)) {
                    return;
                }
                emit cdnApplyFinished(result);
            },
            Qt::QueuedConnection);
    });
}

void CdnSettingsController::testNodes(const QString &ipText)
{
    if (!m_tester) {
        return;
    }
    // 回调在网络线程触发，可能晚于窗口析构。F21/R2-A3 残留竞态：旧实现在网络
    // 线程先 if(!self) 判活、再 invokeMethod(self.data(), ...)，两次操作非原子；
    // 且用 QPointer 指向界面线程对象、却在网络线程拷贝/析构其副本，会争用 QObject
    // guard 链表。改用 shared_ptr<atomic<bool>> 存活令牌（跨线程引用计数原子安全）：
    // 网络线程只投递，判活与 emit 都在界面线程执行，与本对象析构串行，杜绝悬空。
    // R2-P3-03：冻结本次测试代次。取消或新一轮测试会递增，旧回包到达时发现
    // serial 已过期即丢弃，不会把旧结果画到新测试上。
    const quint64 serial = m_test.begin();
    const std::shared_ptr<std::atomic<bool>> alive = m_alive;
    m_tester(ipText, [this, alive, serial](const QStringList &available, const QStringList &rejected) {
        QMetaObject::invokeMethod(
            qApp,
            [this, alive, serial, available, rejected]() {
                if (!alive->load(std::memory_order_acquire)) {
                    return;
                }
                if (!m_test.isCurrent(serial)) {
                    return;
                }
                emit testFinished(available, rejected);
            },
            Qt::QueuedConnection);
    });
}

void CdnSettingsController::cancelTest()
{
    // R2-P3-03：作废在途测试代次，使迟到回包被丢弃。
    m_test.invalidate();
    if (m_testCanceller) {
        m_testCanceller();
    }
}

void CdnSettingsController::requestDnsAddresses()
{
    if (!m_dnsResolver) {
        return;
    }
    // 按配置里选中的地域与解析模式构造查询描述。默认 ecs：取该省电信/联通/
    // 移动的代表网段，向 119.29.29.29 / 223.5.5.5 发带 ECS 选项的 UDP DNS 查询；
    // 备选 httpdns：用同网段代表客户端 IP 调 HTTP 80 接口。地域仅是调度建议值，
    // 实际节点以 DNS 实时返回为准。
    const QString defaultMode = QString::fromLatin1(net::kCdnDnsModeEcs);
    const QString regionKey = m_config != nullptr
        ? m_config->value(core::kCdnDnsRegion, QString()).toString() : QString();
    const QString mode = m_config != nullptr
        ? m_config->value(core::kCdnDnsMode, defaultMode).toString() : defaultMode;
    const net::CdnDnsQuery query = net::cdnDnsQueryForRegion(regionKey, mode);
    // 与 testNodes 同样的跨线程守卫：回调在网络线程触发，用存活令牌判活，
    // 判活与 emit 都在界面线程执行（与析构串行），界面线程执行时再做代次校验，
    // 旧回包不得覆盖新一轮结果。
    const quint64 serial = m_dns.begin();
    const std::shared_ptr<std::atomic<bool>> alive = m_alive;
    m_dnsResolver(query, [this, alive, serial](const QStringList &addresses) {
        QMetaObject::invokeMethod(
            qApp,
            [this, alive, serial, addresses]() {
                if (!alive->load(std::memory_order_acquire) || !m_dns.isCurrent(serial)) {
                    return;
                }
                emit dnsAddressesReady(addresses);
            },
            Qt::QueuedConnection);
    });
}

void CdnSettingsController::cancelDnsWithoutSignal()
{
    m_dns.invalidate();
    m_location.invalidate();
    if (m_dnsCanceller) {
        m_dnsCanceller();
    }
    if (m_ipLocationCanceller) {
        m_ipLocationCanceller();
    }
}

void CdnSettingsController::cancelDns()
{
    cancelDnsWithoutSignal();
    emit dnsCancelled();
}

void CdnSettingsController::requestIpLocations(const QStringList &ips)
{
    if (!m_ipLocationResolver || ips.isEmpty()) {
        return;
    }
    // 与 DNS/探测同构：网络线程回调 → 存活令牌判活 + 界面线程代次校验，
    // 判活与 emit 都在界面线程（与析构串行），旧批次不得覆盖新条目。
    const quint64 serial = m_location.begin();
    const std::shared_ptr<std::atomic<bool>> alive = m_alive;
    m_ipLocationResolver(ips, [this, alive, serial](const QMap<QString, QString> &locations) {
        QMetaObject::invokeMethod(
            qApp,
            [this, alive, serial, locations]() {
                if (!alive->load(std::memory_order_acquire) || !m_location.isCurrent(serial)) {
                    return;
                }
                emit ipLocationReady(locations);
            },
            Qt::QueuedConnection);
    });
}

} // namespace app
