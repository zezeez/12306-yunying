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

void CdnSettingsController::applyConfig()
{
    if (!m_configApplier || m_config == nullptr) {
        return;
    }
    const bool enabled = m_config->value(core::kCdnProxyEnabled, false).toBool();
    const int port = m_config->value(core::kCdnProxyPort, 8899).toInt();
    const QString ips = m_config->value(core::kCdnProxyIpList, QString()).toString();
    m_configApplier(enabled, port, ips);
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
    const quint64 serial = m_testSerial.fetch_add(1, std::memory_order_acq_rel) + 1;
    QPointer<CdnSettingsController> self(this);
    m_tester(ipText, [self, serial](const QStringList &available, const QStringList &rejected) {
        QMetaObject::invokeMethod(
            qApp,
            [self, serial, available, rejected]() {
                if (!self) {
                    return;
                }
                if (serial != self->m_testSerial.load(std::memory_order_acquire)) {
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
    m_testSerial.fetch_add(1, std::memory_order_acq_rel);
    if (m_testCanceller) {
        m_testCanceller();
    }
}

} // namespace app
