#include "app/views/dialogs/settingdialog.h"

#include "app/views/dialogs/settings/candidatesettingspage.h"
#include "app/views/dialogs/settings/generalsettingspage.h"
#include "app/views/dialogs/settings/grabsettingspage.h"
#include "app/views/dialogs/settings/notifysettingspage.h"
#include "app/views/dialogs/settings/paysettingspage.h"
#include "app/views/dialogs/settings/settingspage.h"
#include "app/views/dialogs/settings/wxnotifysettingspage.h"

#include <QTabWidget>
#include <QVBoxLayout>

SettingDialog::SettingDialog(app::NotificationService *notifications, ConfigData *config,
                             core::ConfigService &settings, QWidget *parent)
    : QDialog(parent)
    , m_settings(settings)
    , m_config(config)
    , m_notifications(notifications)
{
}

SettingDialog::~SettingDialog() = default;

void SettingDialog::setUp()
{
    // 构建控件时 setChecked()/setValue() 会触发写配置的回调。这里统一挂起
    // 配置的持久化：初始化只读磁盘，不能反过来把旧值再写一遍。
    core::ConfigService::ConfigWriteGuard writeGuard;

    QTabWidget *tabWidget = new QTabWidget;
    QVBoxLayout *vLayout = new QVBoxLayout;

    // 六个分区共用 m_settings 这一个配置入口与 m_config 这同一份模型。
    m_generalPage = new app::GeneralSettingsPage(m_settings, m_config, m_notifications, this);
    m_grabPage = new app::GrabSettingsPage(m_settings, m_config, m_notifications, this);
    m_candidatePage = new app::CandidateSettingsPage(m_settings, m_config, m_notifications, this);
    m_payPage = new app::PaySettingsPage(m_settings, m_config, m_notifications, this);
    m_notifyPage = new app::NotifySettingsPage(m_settings, m_config, m_notifications, this);
    m_wxNotifyPage = new app::WxNotifySettingsPage(m_settings, m_config, m_notifications, this);

    // 时间服务器换了要重新对时：这是应用级动作，一般设置页只发信号，
    // 由对话框转发给主窗口去做。
    connect(m_generalPage, &app::GeneralSettingsPage::timeSyncRequested,
            this, &SettingDialog::timeSyncRequested);

    m_generalPage->build(tabWidget);
    m_grabPage->build(tabWidget);
    m_candidatePage->build(tabWidget);
    m_payPage->build(tabWidget);
    m_notifyPage->build(tabWidget);
    m_wxNotifyPage->build(tabWidget);

    vLayout->addWidget(tabWidget);
    setLayout(vLayout);
}

// 设置页只展示通知服务的状态，投递本身不挂在对话框生命周期上。
void SettingDialog::wireServiceEvents()
{
    if (m_notifyPage != nullptr) {
        m_notifyPage->wireServiceEvents();
    }
    if (m_wxNotifyPage != nullptr) {
        m_wxNotifyPage->wireServiceEvents();
    }
}

void SettingDialog::closeCandidate()
{
    if (m_candidatePage != nullptr) {
        m_candidatePage->closeCandidate();
    }
}

QVector<bool> SettingDialog::visibleTrainTypes() const
{
    return m_generalPage != nullptr ? m_generalPage->visibleTrainTypes() : QVector<bool>();
}
