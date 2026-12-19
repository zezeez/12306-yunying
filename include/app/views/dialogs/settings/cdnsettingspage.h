#ifndef APP_VIEWS_DIALOGS_SETTINGS_CDNSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_CDNSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <QStringList>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QSpinBox;

namespace app {

// CDN 节点调度设置：开关、代理端口与一行一个的 IP 列表。
// 本页只做控件与 ConfigService 的绑定；解析 IP、拉起/停止子进程都在 net 层。
class CdnSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    CdnSettingsPage(core::ConfigService &settings, const ConfigData *config,
                    app::NotificationService *notifications, QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

    // 网络线程探测结束后由主窗口把结果投递回界面线程显示。
    void showTestResult(const QStringList &available, const QStringList &rejected);

    // 启动时 / CDN 由关到开时 DNS 解析出的 A 记录：追加去重到 IP 列表。
    // 只更新编辑框与配置，不触碰正在运行的代理（由用户手动「应用节点」）。
    void appendDnsAddresses(const QStringList &addresses);

signals:
    // 需要重启/停止本地代理子进程；由 SettingDialog 转给主窗口投递到网络线程。
    void cdnConfigChanged();

    // CDN 开关从关到开：由 SettingDialog 转给主窗口触发一次 DNS A 记录解析。
    void cdnEnabledFromOff();

    // 「测试节点」只探测、不改动正在运行的代理；由主窗口投递到网络线程。
    void cdnTestRequested(const QString &ipText);

private:
    void refreshSummary();
    void refreshControlsEnabled();

    QCheckBox *m_enableCb = nullptr;
    QSpinBox *m_portSb = nullptr;
    QPlainTextEdit *m_ipEdit = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_testResult = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_CDNSETTINGSPAGE_H
