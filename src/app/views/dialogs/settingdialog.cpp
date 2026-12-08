#include "app/views/dialogs/settingdialog.h"

#include "app/views/dialogs/settings/candidatesettingspage.h"
#include "app/views/dialogs/settings/generalsettingspage.h"
#include "app/views/dialogs/settings/grabsettingspage.h"
#include "app/views/dialogs/settings/notifysettingspage.h"
#include "app/views/dialogs/settings/paysettingspage.h"
#include "app/views/dialogs/settings/settingspage.h"
#include "app/views/dialogs/settings/wxnotifysettingspage.h"

#include <QDialogButtonBox>
#include <QCloseEvent>
#include <QFrame>
#include <QLabel>
#include <QScrollArea>
#include <QSettings>
#include <QTabWidget>
#include <QVBoxLayout>

SettingDialog::SettingDialog(app::NotificationService *notifications, const ConfigData *config,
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

    m_tabWidget = new QTabWidget;
    m_tabWidget->setObjectName(QStringLiteral("settingsTabs"));
    // 左侧竖向分类 + 右侧内容：比六个横向页签更像“设置中心”。
    m_tabWidget->setTabPosition(QTabWidget::West);
    m_tabWidget->setDocumentMode(true);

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

    m_generalPage->build(m_tabWidget);
    m_grabPage->build(m_tabWidget);
    m_candidatePage->build(m_tabWidget);
    m_payPage->build(m_tabWidget);
    m_notifyPage->build(m_tabWidget);
    m_wxNotifyPage->build(m_tabWidget);

    // 每个分区都可能比窗口高：统一套一层滚动区，小屏和系统大字体下也能用。
    const int pageCount = m_tabWidget->count();
    for (int index = 0; index < pageCount; ++index) {
        QWidget *page = m_tabWidget->widget(index);
        const QString title = m_tabWidget->tabText(index);
        m_tabWidget->removeTab(index);
        QScrollArea *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(page);
        m_tabWidget->insertTab(index, scroll, title);
    }

    QVBoxLayout *vLayout = new QVBoxLayout(this);
    QLabel *hint = new QLabel(tr("设置会即时保存；修改后关闭本窗口即可。"), this);
    hint->setObjectName(QStringLiteral("settingsHint"));
    vLayout->addWidget(hint);
    vLayout->addWidget(m_tabWidget, 1);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingDialog::close);
    vLayout->addWidget(buttons);

    setWindowTitle(tr("设置"));
    setMinimumSize(720, 520);

    QSettings settings;
    settings.beginGroup(QStringLiteral("SettingsDialog"));
    const QByteArray geometry = settings.value(QStringLiteral("geometry")).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    } else {
        resize(880, 620);
    }
    const int lastIndex = settings.value(QStringLiteral("tabIndex"), 0).toInt();
    if (lastIndex >= 0 && lastIndex < m_tabWidget->count()) {
        m_tabWidget->setCurrentIndex(lastIndex);
    }
    settings.endGroup();
}

void SettingDialog::closeEvent(QCloseEvent *event)
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("SettingsDialog"));
    settings.setValue(QStringLiteral("geometry"), saveGeometry());
    if (m_tabWidget != nullptr) {
        settings.setValue(QStringLiteral("tabIndex"), m_tabWidget->currentIndex());
    }
    settings.endGroup();
    QDialog::closeEvent(event);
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
