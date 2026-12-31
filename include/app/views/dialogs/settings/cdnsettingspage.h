#ifndef APP_VIEWS_DIALOGS_SETTINGS_CDNSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_CDNSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <QHash>
#include <QStringList>

#include "net/contracts/cdn_apply_result.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QTimer;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace app {

// CDN 节点调度设置：开关、代理端口、手动测试 IP 列表与可选节点下拉框。
// 编辑框只服务「测试节点」；DNS 解析与测试通过的 IP 进下拉单选框，
// 当前选中项才是真正投递给 cdnproxy 的唯一 IP。
// 本页只做控件与 ConfigService 的绑定；解析 IP、拉起/停止子进程都在 net 层。
class CdnSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    CdnSettingsPage(core::ConfigService &settings, const ConfigData *config,
                    app::NotificationService *notifications, QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

    // M-11/M-12：重新打开设置窗口时清理上次残留的「正在获取…」文案。
    void clearStaleProgress();

    // 网络线程探测结束后由主窗口把结果投递回界面线程显示：
    // available 追加到下拉框（去重）并请求地理位置；rejected 只显示。
    void showTestResult(const QStringList &available, const QStringList &rejected);

    // 启动时 / CDN 由关到开时 DNS 解析出的地址：只追加到下拉框并自动选中首条
    // 新节点，不回写编辑框、不触碰正在运行的代理（生效统一由「应用节点」完成）。
    // 无论有无新增都会写入终态文案，避免「正在获取…」永久残留。
    void appendDnsAddresses(const QStringList &addresses);

    // 地理位置查询结束：更新对应 IP 的下拉框条目文本。
    void updateDnsAddressLocation(const QString &ip, const QString &location);

    // 地域 DNS 解析结束：把该地域节点的解析提示写到结果标签。
    void showRegionDnsResult(const QString &message);

    // M-7：CDN 配置应用的真实终态（已在界面线程）。取代旧实现「已提交成功」
    // 的固定文案：Disabled/ParseError/ProbeFailed/ProbePassed/Applied/
    // StartFailed 各自如实渲染，失败带原因。
    void showApplyResult(const net::CdnApplyResult &result);

    // 为下拉框内所有「尚未带位置文字」的条目请求一次地理位置。
    // 启动完成后由主窗口调用：从 kCdnProxySelectedIp 恢复的首项在 build()
    // 阶段只 addItem 了纯 IP（当时 MainWindow 尚未连接转发信号），必须在这里
    // 补查一次。DNS/测试回包也走同一入口，保证每次都覆盖全部待定位条目，
    // 避免 RoundToken 作废旧代次时把首项或新增项漏掉。
    void requestLocationsForPending();

    // L61：是否有已选节点但尚未点击“应用节点”的更改（关窗提醒用）。
    bool hasUnappliedChanges() const;

signals:
    // 需要重启/停止本地代理子进程；由 SettingDialog 转给主窗口投递到网络线程。
    void cdnConfigChanged();

    // CDN 开关从关到开：由 SettingDialog 转给主窗口触发一次 DNS A 记录解析。
    void cdnEnabledFromOff();

    // 「测试节点」只探测、不改动正在运行的代理；由主窗口投递到网络线程。
    void cdnTestRequested(const QString &ipText);

    // L-20：关闭 CDN 时取消在途 DNS 解析，避免迟到回包改界面/改已应用节点。
    void cdnDnsCancelRequested();

    // 新进入下拉框的 IP 需要查询地理位置；由对话框转发给控制器投递到网络线程。
    void cdnLocationRequested(const QStringList &ips);

    // 用户选定地域：由对话框转发给控制器，按该地域 DNS 解析节点（不自动启用代理）。
    void cdnRegionDnsRequested(const QString &regionKey);

private:
    // 把地址追加进下拉单选框（按 IP 去重），返回本次实际新增的 IP。
    QStringList addAddressesToCombo(const QStringList &addresses);
    QString currentSelectedIp() const;
    // 条目文本仍是纯 IP（等于 itemData）即视为尚未带位置文字。
    QStringList pendingLocationIps() const;
    void refreshSummary();
    void refreshControlsEnabled();
    void setApplyDirty(bool dirty);
    // I87：测试/解析请求期间禁用测试与应用按钮，避免重复发请求。
    void setCdnBusy(bool busy);

    QCheckBox *m_enableCb = nullptr;
    QSpinBox *m_portSb = nullptr;
    QComboBox *m_modeCombo = nullptr;
    QComboBox *m_regionCombo = nullptr;
    QComboBox *m_ipCombo = nullptr;
    // L-19：IP → 下拉框条目索引。条目只增不删，索引长期有效；
    // updateDnsAddressLocation 用它替代逐条线性扫描（每批位置回包 O(n²) → O(n)）。
    QHash<QString, int> m_ipComboIndex;
    QPlainTextEdit *m_ipEdit = nullptr;
    QTimer *m_ipSaveTimer = nullptr;
    bool m_busy = false;
    QPushButton *m_testPb = nullptr;
    QPushButton *m_applyPb = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_testResult = nullptr;
    QLabel *m_enableRejectHint = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_CDNSETTINGSPAGE_H
