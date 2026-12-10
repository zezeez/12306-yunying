#include "app/controllers/cdnsettingscontroller.h"

#include "core/config/config_keys.h"
#include "core/config/config_service.h"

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
    // 回调在网络线程触发，可能晚于窗口析构。用 QPointer 保护本控制器：
    // 第一道闸在网络线程判活，invokeMethod 以本对象为接收者排回它所属的界面线程，
    // 若投递窗口期内本对象析构，Qt 会丢弃排队事件；界面线程内再判活一次。
    QPointer<CdnSettingsController> self(this);
    m_tester(ipText, [self](const QStringList &available, const QStringList &rejected) {
        if (!self) {
            return;
        }
        QMetaObject::invokeMethod(
            self.data(),
            [self, available, rejected]() {
                if (!self) {
                    return;
                }
                emit self->testFinished(available, rejected);
            },
            Qt::QueuedConnection);
    });
}

void CdnSettingsController::cancelTest()
{
    if (m_testCanceller) {
        m_testCanceller();
    }
}

} // namespace app
