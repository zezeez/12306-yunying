#include "app/controllers/cdnsettingscontroller.h"

#include "core/config/config_keys.h"
#include "core/config/config_service.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>

namespace app {

CdnSettingsController::CdnSettingsController(core::ConfigService *config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
}

CdnSettingsController::~CdnSettingsController()
{
    // A4/T1：控制器析构时先清掉网络侧在途探测回调。它经 executor 投递，
    // 与随后 main() 里的 delete stack 在同一网络线程按 FIFO 执行，先取消回调、
    // 再销毁网络栈——不再依赖 NetworkStack 那个太晚的 cancel。
    cancelTest();
    cancelDns();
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
    m_configApplier(enabled, port, selectedIp);
}

void CdnSettingsController::testNodes(const QString &ipText)
{
    if (!m_tester) {
        return;
    }
    // 回调在网络线程触发，可能晚于窗口析构。F21/R2-A3 残留竞态：旧实现
    // 在网络线程先 if(!self) 判活，再 invokeMethod(self.data(), ...)，两次
    // 操作非原子——GUI 线程可能在间隙完成析构，self.data() 变成悬空指针。
    // 改为以 qApp 作为 invocation context：QObject 析构时 Qt 自动丢弃指向它的
    // 排队事件，不依赖裸指针；界面线程执行时再用 QPointer 弱引用判活一次。
    // R2-P3-03：冻结本次测试代次。取消或新一轮测试会递增，旧回包到达时
    // 发现 serial 已过期即丢弃，不会把旧结果画到新测试上。
    const quint64 serial = m_test.begin();
    QPointer<CdnSettingsController> self(this);
    m_tester(ipText, [self, serial](const QStringList &available, const QStringList &rejected) {
        QMetaObject::invokeMethod(
            qApp,
            [self, serial, available, rejected]() {
                if (!self) {
                    return;
                }
                if (!self->m_test.isCurrent(serial)) {
                    return;
                }
                emit self->testFinished(available, rejected);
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
    // 与 testNodes 同样的跨线程守卫：回调在网络线程触发，用 qApp 作 invocation
    // context（QObject 析构时 Qt 自动丢弃指向它的排队事件），界面线程执行时
    // 再用 QPointer 判活 + 代次校验，旧回包不得覆盖新一轮结果。
    const quint64 serial = m_dns.begin();
    QPointer<CdnSettingsController> self(this);
    m_dnsResolver([self, serial](const QStringList &addresses) {
        QMetaObject::invokeMethod(
            qApp,
            [self, serial, addresses]() {
                if (!self || !self->m_dns.isCurrent(serial)) {
                    return;
                }
                emit self->dnsAddressesReady(addresses);
            },
            Qt::QueuedConnection);
    });
}

void CdnSettingsController::cancelDns()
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

void CdnSettingsController::requestIpLocations(const QStringList &ips)
{
    if (!m_ipLocationResolver || ips.isEmpty()) {
        return;
    }
    // 与 DNS/探测同构：网络线程回调 → qApp invocation context → 界面线程
    // QPointer 判活 + RoundToken 代次校验，旧批次不得覆盖新条目。
    const quint64 serial = m_location.begin();
    QPointer<CdnSettingsController> self(this);
    m_ipLocationResolver(ips, [self, serial](const QMap<QString, QString> &locations) {
        QMetaObject::invokeMethod(
            qApp,
            [self, serial, locations]() {
                if (!self || !self->m_location.isCurrent(serial)) {
                    return;
                }
                emit self->ipLocationReady(locations);
            },
            Qt::QueuedConnection);
    });
}

} // namespace app
