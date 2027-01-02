#ifndef SETTINGDIALOG_H
#define SETTINGDIALOG_H

#include <QDialog>
#include <atomic>
#include <memory>
#include <QMap>
#include <QStringList>

#include "core/config/config_service.h"
#include "net/contracts/cdn_apply_result.h"

class ConfigData;
class QTabWidget;
class QListWidget;
class QLabel;
class QTimer;
class QCloseEvent;
class QShowEvent;

namespace app {
class SettingsPage;
class NotificationService;
class GeneralSettingsPage;
class AppearanceSettingsPage;
class GrabSettingsPage;
class CandidateSettingsPage;
class CdnSettingsPage;
class NotifySettingsPage;
class WxNotifySettingsPage;
class WebhookNotifySettingsPage;
class PaySettingsPage;
}

// 设置对话框：现在只做编排，不再自己建控件。
//
// 六个页签的内容分别由 app::SettingsPage 的六个分区类承载，不再全挤在
// 本类里（否则改一个页签要在 1300 多行、八十多个 connect 里翻另外五个）。
// 本类只剩三件事：
// * 持有全设置页共用的那一个 ConfigService 与 ConfigData；
// * 建好六个分区并挂到页签上；
// * 把对外的几个窄接口转发给对应分区。
class SettingDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingDialog(app::NotificationService *notifications, const ConfigData *config,
                           core::ConfigService &settings, QWidget *parent = nullptr);
    ~SettingDialog() override;

    // 构建六个页签。
    void setUp();

    // 邮件/微信通知/候补结束这几类网络事件由各设置分区自己订阅。
    void wireServiceEvents();

    // 定时抢票排队/抢票中同步设置页锁定提示。
    void setGrabFixedTimeLocked(bool pending, bool grabbing);

public slots:
    // Close/X/Esc 三路汇聚点，统一保存窗口几何与上次页签。
    void done(int result) override;

    // 清单里的「编辑」请求：直接落到对应页签并打开窗口。
    void showSettingsPage(const QString &pageKey);

    // 节点探测结束（已在界面线程）：把可用/不可用清单回写 CDN 设置页。
    void showCdnTestResult(const QStringList &available, const QStringList &rejected);

    // DNS 解析出的地址（已在界面线程）：追加到 CDN 节点下拉框。
    void appendCdnDnsAddresses(const QStringList &addresses);

    // 地理位置查询结束（已在界面线程）：更新下拉框对应条目。
    void updateCdnIpLocation(const QMap<QString, QString> &locations);

    // 地域 DNS 解析提示（已在界面线程）：显示到 CDN 设置页。
    void showRegionDnsResult(const QString &message);

    // CDN 配置应用的真实终态（已在界面线程）：显示到 CDN 设置页。
    void showCdnApplyResult(const net::CdnApplyResult &result);

    // 启动完成后为下拉框内尚未带位置的条目（含从配置恢复的首项）补查一次位置。
    void requestCdnNodeLocations();

signals:
    // 时间服务器变更后请求主窗口重新对时（应用级动作，不归设置页做）。
    void timeSyncRequested();

    // 外观主题切换（light/dark/system）转发自外观设置页。
    void appearanceThemeChanged(const QString &mode);
    // 顶栏渐变预设切换转发自外观设置页。
    void appearanceTopGradientChanged(const QString &presetId);

    // 关闭 CDN 时取消在途 DNS 解析。
    void cdnDnsCancelRequested();

    // 候补/支付开关变了：主窗口据此刷新抢票清单里的只读状态。
    void optionalSettingChanged();

    // 匿名查询从关切到开：主窗口投递一次匿名引导到网络线程。
    void anonymousQueryEnabled();

    // CDN 配置变了：主窗口把启用状态、端口和 IP 文本投递到网络线程。
    void cdnConfigChanged();

    // CDN 开关从关到开：主窗口触发一次 DNS A 记录解析。
    void cdnEnabledFromOff();

    // 新进入下拉框的 IP（DNS 解析 / 测试通过）需要查询地理位置。
    void cdnLocationRequested(const QStringList &ips);

    // CDN 设置页请求测试节点：只探测，不改动正在运行的代理。
    void cdnTestRequested(const QString &ipText);

    // 用户选定地域 DNS：主窗口据此按该地域 DNS 解析节点并加入下拉框。
    void cdnRegionDnsRequested(const QString &regionKey);

protected:
    // 记住窗口尺寸与上次打开的页签；设置本身是即时保存的。
    void closeEvent(QCloseEvent *event) override;
    // 重新打开时清理上次残留的「正在获取…」文案。
    void showEvent(QShowEvent *event) override;

private:
    // X/Esc/关闭共用的 CDN 未应用确认，返回 true 表示允许关闭。
    bool confirmUnappliedCdn();
    void commitAllPendingEdits();
    // 配置写入仍只有 ConfigService 一个入口；六个分区共用这一个实例，
    // 避免在几十个槽里反复构造 QSettings（同一个键被不同实例读写时容易读到旧值）。
    core::ConfigService &m_settings;
    // 配置由主窗口注入：设置页读写的是同一份 ConfigData，不再自己取单例。
    const ConfigData *m_config = nullptr;
    // 通知投递在服务里，不在对话框里；设置页只在需要时用它发测试消息。
    app::NotificationService *m_notifications = nullptr;

    app::GeneralSettingsPage *m_generalPage = nullptr;
    app::AppearanceSettingsPage *m_appearancePage = nullptr;
    app::GrabSettingsPage *m_grabPage = nullptr;
    app::CandidateSettingsPage *m_candidatePage = nullptr;
    app::CdnSettingsPage *m_cdnPage = nullptr;
    app::NotifySettingsPage *m_notifyPage = nullptr;
    app::WxNotifySettingsPage *m_wxNotifyPage = nullptr;
    app::WebhookNotifySettingsPage *m_webhookPage = nullptr;
    app::PaySettingsPage *m_payPage = nullptr;
    QTabWidget *m_tabWidget = nullptr;
    // 左侧分类用列表实现：QTabWidget::West 会把页签文字竖排，列表则天然横排。
    // QTabWidget 只负责承载各分区页面与切换逻辑，它的 tabBar 不显示。
    QListWidget *m_categoryList = nullptr;
    // closeEvent 与 done(Rejected) 共用确认，用户点「仍要关闭」后避免二次弹框。
    bool m_cdnCloseConfirmed = false;
    QLabel *m_saveStatusLabel = nullptr;
    QTimer *m_saveStatusTimer = nullptr;
    // 对话框存活标记：写观察者跨越任意线程，只捕获这个原子量，指针与控件只在 GUI 线程访问。
    std::shared_ptr<std::atomic<bool>> m_alive = std::make_shared<std::atomic<bool>>(true);
};

#endif // SETTINGDIALOG_H
