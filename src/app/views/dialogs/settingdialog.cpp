#include "app/views/dialogs/settingdialog.h"

#include "app/views/dialogs/settings/candidatesettingspage.h"
#include "app/views/dialogs/settings/cdnsettingspage.h"
#include "app/views/dialogs/settings/generalsettingspage.h"
#include "app/views/dialogs/settings/grabsettingspage.h"
#include "app/views/dialogs/settings/notifysettingspage.h"
#include "app/views/dialogs/settings/paysettingspage.h"
#include "app/views/dialogs/settings/settingspage.h"
#include "app/views/dialogs/settings/wxnotifysettingspage.h"
#include "core/config/config_keys.h"
#include "core/config/config_schema.h"

#include <QDialogButtonBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMetaObject>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QGuiApplication>
#include <QScreen>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

SettingDialog::SettingDialog(app::NotificationService *notifications, const ConfigData *config,
                             core::ConfigService &settings, QWidget *parent)
    : QDialog(parent)
    , m_settings(settings)
    , m_config(config)
    , m_notifications(notifications)
{
    // R2-H3：非空契约。七个设置页（含微信/邮件"测试"按钮）都解引用这个
    // 指针，绝不能为空。旧构造顺序把它设成 nullptr 时编译与测试都无感，
    // 点微信"测试"即崩溃。构造期断言把这类顺序错误前置到可见处。
    Q_ASSERT(m_notifications != nullptr);
}

SettingDialog::~SettingDialog()
{
    m_settings.setWriteObserver(nullptr);
}

void SettingDialog::setUp()
{
    // release 下 Q_ASSERT 被裁掉：这里再留一道防线，空指针时直接拒绝构建
    // 七个页面，而不是让它们各自持有 nullptr 后在运行期随机崩溃。
    // （不写日志：生产代码日志出口统一走 LogBus，见 check_log_sinks.py。）
    if (m_notifications == nullptr) {
        return;
    }
    // 构建控件时 setChecked()/setValue() 会触发写配置的回调。这里统一挂起
    // 配置的持久化：初始化只读磁盘，不能反过来把旧值再写一遍。
    core::ConfigService::ConfigWriteGuard writeGuard;

    m_tabWidget = new QTabWidget;
    m_tabWidget->setObjectName(QStringLiteral("settingsTabs"));
    // 左侧分类 + 右侧内容的布局由外部列表实现：QTabWidget::West 会把文字
    // 旋转 90° 竖排，列表则天然横排；这里只保留页签承载与切换逻辑。
    m_tabWidget->tabBar()->hide();
    m_tabWidget->setDocumentMode(true);

    // 七个分区共用 m_settings 这一个配置入口与 m_config 这同一份模型。
    m_generalPage = new app::GeneralSettingsPage(m_settings, m_config, m_notifications, this);
    m_grabPage = new app::GrabSettingsPage(m_settings, m_config, m_notifications, this);
    m_candidatePage = new app::CandidateSettingsPage(m_settings, m_config, m_notifications, this);
    m_cdnPage = new app::CdnSettingsPage(m_settings, m_config, m_notifications, this);
    m_payPage = new app::PaySettingsPage(m_settings, m_config, m_notifications, this);
    m_notifyPage = new app::NotifySettingsPage(m_settings, m_config, m_notifications, this);
    m_wxNotifyPage = new app::WxNotifySettingsPage(m_settings, m_config, m_notifications, this);

    // 时间服务器换了要重新对时：这是应用级动作，一般设置页只发信号，
    // 由对话框转发给主窗口去做。
    connect(m_generalPage, &app::GeneralSettingsPage::timeSyncRequested,
            this, &SettingDialog::timeSyncRequested);
    connect(m_generalPage, &app::GeneralSettingsPage::appearanceThemeChanged,
            this, &SettingDialog::appearanceThemeChanged);
    connect(m_generalPage, &app::GeneralSettingsPage::anonymousQueryEnabled,
            this, &SettingDialog::anonymousQueryEnabled);

    // 候补/支付的开关留在各自分区，清单只读展示状态；这里把变更转发出去。
    connect(m_candidatePage, &app::CandidateSettingsPage::optionalSettingChanged,
            this, &SettingDialog::optionalSettingChanged);
    connect(m_payPage, &app::PaySettingsPage::optionalSettingChanged,
            this, &SettingDialog::optionalSettingChanged);
    connect(m_cdnPage, &app::CdnSettingsPage::cdnConfigChanged,
            this, &SettingDialog::cdnConfigChanged);
    connect(m_cdnPage, &app::CdnSettingsPage::cdnEnabledFromOff,
            this, &SettingDialog::cdnEnabledFromOff);
    connect(m_cdnPage, &app::CdnSettingsPage::cdnTestRequested,
            this, &SettingDialog::cdnTestRequested);
    connect(m_cdnPage, &app::CdnSettingsPage::cdnLocationRequested,
            this, &SettingDialog::cdnLocationRequested);
    connect(m_cdnPage, &app::CdnSettingsPage::cdnRegionDnsRequested,
            this, &SettingDialog::cdnRegionDnsRequested);
    connect(m_cdnPage, &app::CdnSettingsPage::cdnDnsCancelRequested,
            this, &SettingDialog::cdnDnsCancelRequested);

    // I88：七个一级页统一「XX 设置」命名，按主流程→支付→通知→工具（CDN）排序。
    m_generalPage->build(m_tabWidget);
    m_grabPage->build(m_tabWidget);
    m_candidatePage->build(m_tabWidget);
    m_payPage->build(m_tabWidget);
    m_notifyPage->build(m_tabWidget);
    m_wxNotifyPage->build(m_tabWidget);
    m_cdnPage->build(m_tabWidget);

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

    // 左侧分类项与 QTabWidget 的页签一一对应；只同步当前项，不复制页面内容。
    m_categoryList = new QListWidget;
    m_categoryList->setObjectName(QStringLiteral("settingsCategories"));
    m_categoryList->setFixedWidth(124);
    m_categoryList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // gap-32：列表默认会把 Tab 留在项间导航，键盘用户无法进入右侧页面内容。
    // 显式关闭项内 Tab 导航，让 Tab 正常把焦点交给下一个控件（页签内容）。
    m_categoryList->setTabKeyNavigation(false);
    for (int index = 0; index < m_tabWidget->count(); ++index) {
        m_categoryList->addItem(m_tabWidget->tabText(index));
    }
    connect(m_categoryList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_tabWidget != nullptr && row >= 0 && row < m_tabWidget->count()
            && m_tabWidget->currentIndex() != row) {
            m_tabWidget->setCurrentIndex(row);
        }
    });
    connect(m_tabWidget, &QTabWidget::currentChanged, this, [this](int index) {
        if (m_categoryList == nullptr) {
            return;
        }
        const QSignalBlocker blocker(m_categoryList);
        m_categoryList->setCurrentRow(index);
        // #61：CDN「应用节点」按钮在默认窗口高度下常在滚动区外；切到该页时
        // 自动滚动到按钮可见，用户不必自己找滚动条。已可见时滚动区不会移动。
        if (m_tabWidget == nullptr || index < 0 || index >= m_tabWidget->count()) {
            return;
        }
        QWidget *page = m_tabWidget->widget(index);
        if (page == nullptr || page->findChild<QPushButton *>(QStringLiteral("cdnApplyButton")) == nullptr) {
            return;
        }
        auto *scroll = qobject_cast<QScrollArea *>(page);
        if (scroll != nullptr) {
            scroll->ensureWidgetVisible(scroll->widget()->findChild<QPushButton *>(
                                            QStringLiteral("cdnApplyButton")), 0, 16);
        }
    });

    QHBoxLayout *contentLayout = new QHBoxLayout;
    contentLayout->addWidget(m_categoryList, 0);
    contentLayout->addWidget(m_tabWidget, 1);

    QVBoxLayout *vLayout = new QVBoxLayout(this);
    // L61 / UI-4：绝大多数页即时保存，只有 CDN 节点选择需点「应用节点」后生效；
    // 顶部说明与底部「已自动保存」反馈一致，避免用户怀疑是否落盘。
    QLabel *hint = new QLabel(tr("各页修改即时保存；带“应用”按钮的项需点击后生效"), this);
    hint->setObjectName(QStringLiteral("settingsHint"));
    vLayout->addWidget(hint);
    vLayout->addLayout(contentLayout, 1);

    // UI-4：底部提供当前页「恢复默认值」与持久的自动保存状态反馈（不做逐项撤销）。
    QHBoxLayout *footer = new QHBoxLayout;
    QPushButton *restorePb = new QPushButton(tr("恢复本页默认值"), this);
    restorePb->setObjectName(QStringLiteral("restoreDefaultsButton"));
    restorePb->setAutoDefault(false);
    m_saveStatusLabel = new QLabel(tr("修改即时保存"), this);
    m_saveStatusLabel->setObjectName(QStringLiteral("settingsSaveStatus"));
    m_saveStatusTimer = new QTimer(this);
    m_saveStatusTimer->setSingleShot(true);
    m_saveStatusTimer->setInterval(2500);
    connect(m_saveStatusTimer, &QTimer::timeout, this, [this]() {
        if (m_saveStatusLabel != nullptr) {
            m_saveStatusLabel->setText(tr("修改即时保存"));
        }
    });
    // core 不持有 QObject：通过窄回调把写入事实交给界面层，再用 queued invokeMethod
    // 切回界面线程更新状态标签（QPointer 保证对话框析构后不再解引用）。
    QPointer<SettingDialog> weakThis(this);
    m_settings.setWriteObserver([weakThis]() {
        if (weakThis.isNull()) {
            return;
        }
        const int generation = weakThis->m_restoreGeneration;
        QMetaObject::invokeMethod(
            weakThis.data(),
            [weakThis, generation]() {
                if (weakThis.isNull() || weakThis->m_restoreGeneration != generation) {
                    return;
                }
                if (weakThis->m_saveStatusLabel != nullptr) {
                    weakThis->m_saveStatusLabel->setText(tr("✓ 已自动保存"));
                }
                if (weakThis->m_saveStatusTimer != nullptr) {
                    weakThis->m_saveStatusTimer->start();
                }
            },
            Qt::QueuedConnection);
    });
    connect(restorePb, &QPushButton::clicked, this, &SettingDialog::restoreCurrentPageDefaults);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingDialog::close);
    footer->addWidget(restorePb);
    footer->addStretch(1);
    footer->addWidget(m_saveStatusLabel);
    footer->addWidget(buttons);
    vLayout->addLayout(footer);

    setWindowTitle(tr("设置"));
    // M17：小屏/高缩放下 520 的最小高度会把底部 Close 挤出屏幕。
    QScreen *screen = QGuiApplication::screenAt(parentWidget() != nullptr
                                                    ? parentWidget()->geometry().center()
                                                    : QPoint());
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    const QRect avail = screen != nullptr ? screen->availableGeometry() : QRect();
    const int maxMinHeight = avail.height() > 0 ? qMax(240, avail.height() - 40) : 400;
    const int minHeight = qMin(400, maxMinHeight);
    setMinimumSize(qMin(720, avail.width() > 0 ? qMax(320, avail.width() - 40) : 720), minHeight);

    // F30：UI 状态也走注册键 + ConfigService，键路径与旧 QSettings 一致。
    const QByteArray geometry = m_settings.value(core::kSettingsDialogGeometry).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    } else {
        const int w = avail.width() > 0 ? qMin(880, qMax(minimumWidth(), avail.width() - 40)) : 880;
        const int h = avail.height() > 0 ? qMin(620, qMax(minHeight, avail.height() - 40)) : 620;
        resize(w, h);
        if (avail.isValid()) {
            move(avail.x() + (avail.width() - w) / 2, avail.y() + (avail.height() - h) / 2);
        }
    }
    // 恢复的几何可能来自更大的显示器：只做屏幕内钳制，不改用户尺寸偏好。
    if (avail.isValid()) {
        QRect geo = frameGeometry();
        if (geo.width() > avail.width()) {
            geo.setWidth(avail.width());
        }
        if (geo.height() > avail.height()) {
            geo.setHeight(avail.height());
        }
        if (geo.right() > avail.right()) {
            geo.moveRight(avail.right());
        }
        if (geo.bottom() > avail.bottom()) {
            geo.moveBottom(avail.bottom());
        }
        if (geo.left() < avail.left()) {
            geo.moveLeft(avail.left());
        }
        if (geo.top() < avail.top()) {
            geo.moveTop(avail.top());
        }
        if (geo != frameGeometry()) {
            setGeometry(geo);
        }
    }
    const int lastIndex = m_settings.value(core::kSettingsDialogTabIndex).toInt();
    if (lastIndex >= 0 && lastIndex < m_tabWidget->count()) {
        m_tabWidget->setCurrentIndex(lastIndex);
    }
    // 列表建好时页签可能早已选中，补一次同步；挡住信号避免反向再写页签。
    {
        const QSignalBlocker blocker(m_categoryList);
        m_categoryList->setCurrentRow(m_tabWidget->currentIndex());
    }
}

bool SettingDialog::confirmUnappliedCdn()
{
    // M27：X/Esc/关闭共用同一出口，Esc 不再绕过「CDN 节点未应用」提醒。
    // closeEvent 会继续走 QDialog::closeEvent→reject()→done(Rejected)，
    // 用 m_cdnCloseConfirmed 保证同一次关闭只弹一次确认框。
    if (m_cdnCloseConfirmed || m_cdnPage == nullptr || !m_cdnPage->hasUnappliedChanges()) {
        return true;
    }
    QMessageBox box(QMessageBox::Warning, tr("有未应用的 CDN 节点"),
                    tr("CDN 节点选择已修改，但尚未点击“应用节点”，关闭窗口不会生效。\n"
                       "要现在返回点击“应用节点”吗？"),
                    QMessageBox::NoButton, this);
    QPushButton *stayPb = box.addButton(tr("返回应用"), QMessageBox::RejectRole);
    QPushButton *closePb = box.addButton(tr("仍要关闭"), QMessageBox::DestructiveRole);
    stayPb->setAutoDefault(false);
    closePb->setAutoDefault(false);
    box.setDefaultButton(stayPb);
    stayPb->setDefault(true);
    box.exec();
    if (box.clickedButton() != closePb) {
        // 切到 CDN 页方便用户直接点“应用节点”。
        if (m_tabWidget != nullptr) {
            for (int i = 0; i < m_tabWidget->count(); ++i) {
                QWidget *pageWidget = m_tabWidget->widget(i);
                if (pageWidget != nullptr
                    && pageWidget->findChild<QComboBox *>(QStringLiteral("cdnNodeCombo")) != nullptr) {
                    m_tabWidget->setCurrentIndex(i);
                    break;
                }
            }
        }
        return false;
    }
    m_cdnCloseConfirmed = true;
    return true;
}

void SettingDialog::commitAllPendingEdits()
{
    for (app::SettingsPage *page : {static_cast<app::SettingsPage *>(m_generalPage),
                                    static_cast<app::SettingsPage *>(m_grabPage),
                                    static_cast<app::SettingsPage *>(m_candidatePage),
                                    static_cast<app::SettingsPage *>(m_cdnPage),
                                    static_cast<app::SettingsPage *>(m_notifyPage),
                                    static_cast<app::SettingsPage *>(m_wxNotifyPage),
                                    static_cast<app::SettingsPage *>(m_payPage)}) {
        if (page != nullptr) {
            page->commitPendingEdits();
        }
    }
}

void SettingDialog::closeEvent(QCloseEvent *event)
{
    if (!confirmUnappliedCdn()) {
        event->ignore();
        return;
    }
    commitAllPendingEdits();
    m_settings.setValue(core::kSettingsDialogGeometry, saveGeometry());
    if (m_tabWidget != nullptr) {
        m_settings.setValue(core::kSettingsDialogTabIndex, m_tabWidget->currentIndex());
    }
    QDialog::closeEvent(event);
}

void SettingDialog::done(int result)
{
    // L78/M27：Esc 走 reject()→done() 不触发 closeEvent；在 done() 统一做
    // CDN 未应用确认与位置/页签保存，确保三路都落盘且不被绕过。
    if (result == QDialog::Rejected && !confirmUnappliedCdn()) {
        return;
    }
    commitAllPendingEdits();
    if (m_tabWidget != nullptr) {
        m_settings.setValue(core::kSettingsDialogGeometry, saveGeometry());
        m_settings.setValue(core::kSettingsDialogTabIndex, m_tabWidget->currentIndex());
    }
    QDialog::done(result);
}

void SettingDialog::showEvent(QShowEvent *event)
{
    m_cdnCloseConfirmed = false;
    QDialog::showEvent(event);
    if (m_cdnPage != nullptr) {
        m_cdnPage->clearStaleProgress();
    }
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

void SettingDialog::showSettingsPage(const QString &pageKey)
{
    if (m_tabWidget == nullptr) {
        return;
    }
    // UI-8：按稳定页 ID 而非中文页签标题跳转；翻译或改名不影响定位。
    // 索引与 setUp() 中七个分区的 build() 顺序一致。
    int target = -1;
    if (pageKey == QLatin1String("general")) target = 0;
    else if (pageKey == QLatin1String("grab")) target = 1;
    else if (pageKey == QLatin1String("candidate")) target = 2;
    else if (pageKey == QLatin1String("pay")) target = 3;
    else if (pageKey == QLatin1String("notify")) target = 4;
    else if (pageKey == QLatin1String("wxnotify")) target = 5;
    else if (pageKey == QLatin1String("cdn")) target = 6;
    if (target >= 0 && target < m_tabWidget->count()) {
        m_tabWidget->setCurrentIndex(target);
    }
    show();
    raise();
    activateWindow();
}

void SettingDialog::showCdnTestResult(const QStringList &available, const QStringList &rejected)
{
    if (m_cdnPage != nullptr) {
        m_cdnPage->showTestResult(available, rejected);
    }
}

void SettingDialog::appendCdnDnsAddresses(const QStringList &addresses)
{
    if (m_cdnPage != nullptr) {
        m_cdnPage->appendDnsAddresses(addresses);
    }
}

void SettingDialog::showRegionDnsResult(const QString &message)
{
    if (m_cdnPage != nullptr) {
        m_cdnPage->showRegionDnsResult(message);
    }
}

void SettingDialog::showCdnApplyResult(const net::CdnApplyResult &result)
{
    if (m_cdnPage != nullptr) {
        m_cdnPage->showApplyResult(result);
    }
}

void SettingDialog::updateCdnIpLocation(const QMap<QString, QString> &locations)
{
    if (m_cdnPage == nullptr) {
        return;
    }
    for (auto it = locations.constBegin(); it != locations.constEnd(); ++it) {
        m_cdnPage->updateDnsAddressLocation(it.key(), it.value());
    }
}

void SettingDialog::requestCdnNodeLocations()
{
    if (m_cdnPage != nullptr) {
        m_cdnPage->requestLocationsForPending();
    }
}

void SettingDialog::setGrabFixedTimeLocked(bool pending, bool grabbing)
{
    if (m_grabPage != nullptr) {
        m_grabPage->setFixedTimeLocked(pending, grabbing);
    }
}

QStringList SettingDialog::keyPrefixesForPage(int index) const
{
    // 顺序与 setUp() 中七个分区的 build() 顺序一致。
    switch (index) {
    case 0:
        return {QStringLiteral("setting/"), QStringLiteral("login/"),
                QStringLiteral("query_ticket/"), QStringLiteral("seat_type/"),
                QStringLiteral("train/"), QStringLiteral("ticket/"),
                QStringLiteral("Appearance/")};
    case 1:
        return {QStringLiteral("grab_setting/")};
    case 2:
        return {QStringLiteral("candidate_setting/")};
    case 3:
        return {QStringLiteral("pay_setting/")};
    case 4:
        return {QStringLiteral("email_notify/")};
    case 5:
        return {QStringLiteral("wx_notify/")};
    case 6:
        return {QStringLiteral("cdn_proxy/")};
    default:
        return {};
    }
}

app::SettingsPage *SettingDialog::settingsPageAt(int index) const
{
    switch (index) {
    case 0: return m_generalPage;
    case 1: return m_grabPage;
    case 2: return m_candidatePage;
    case 3: return m_payPage;
    case 4: return m_notifyPage;
    case 5: return m_wxNotifyPage;
    case 6: return m_cdnPage;
    default: return nullptr;
    }
}

void SettingDialog::restoreCurrentPageDefaults()
{
    if (m_tabWidget == nullptr) {
        return;
    }
    const int index = m_tabWidget->currentIndex();
    app::SettingsPage *page = settingsPageAt(index);
    const QStringList prefixes = keyPrefixesForPage(index);
    if (page == nullptr || prefixes.isEmpty()) {
        return;
    }
    const QString pageTitle = m_tabWidget->tabText(index);
    QMessageBox box(QMessageBox::Question, tr("恢复默认值"),
                    tr("将「%1」恢复为默认值？\n"
                       "仅影响本页设置，已保存的账号与凭据不会被清除。")
                        .arg(pageTitle),
                    QMessageBox::NoButton, this);
    QPushButton *cancelPb = box.addButton(tr("取消"), QMessageBox::RejectRole);
    QPushButton *restorePb = box.addButton(tr("恢复默认值"), QMessageBox::AcceptRole);
    cancelPb->setAutoDefault(false);
    restorePb->setAutoDefault(false);
    box.setDefaultButton(cancelPb);
    box.exec();
    if (box.clickedButton() != restorePb) {
        return;
    }

    // 凭据键不参与批量恢复：避免「恢复默认」意外清掉用户密码/授权码。
    const QSet<QString> credentials = {
        QString::fromLatin1(core::kLoginPasswd),
        QString::fromLatin1(core::kLoginUsername),
        QString::fromLatin1(core::kLoginKeepPasswd),
        QString::fromLatin1(core::kEmailNotifyAuthCode),
        QString::fromLatin1(core::kEmailNotifyKeepAuthCode),
        QString::fromLatin1(core::kWxNotifySendKey),
        QString::fromLatin1(core::kWxNotifyKeepSendKey),
    };
    for (const core::ConfigField &field : core::configFields()) {
        const QString key = QString::fromLatin1(field.key);
        if (credentials.contains(key)) {
            continue;
        }
        bool matches = false;
        for (const QString &prefix : prefixes) {
            if (key.startsWith(prefix)) {
                matches = true;
                break;
            }
        }
        if (matches) {
            m_settings.setValue(key, core::effectiveDefaultValue(field));
        }
    }

    // 重建当前页控件以即时反映默认值；页对象与对话框之间的信号保持连接。
    QWidget *oldScroll = m_tabWidget->widget(index);
    m_tabWidget->removeTab(index);
    delete oldScroll;
    page->build(m_tabWidget);
    const int added = m_tabWidget->count() - 1;
    QWidget *newPage = m_tabWidget->widget(added);
    const QString newTitle = m_tabWidget->tabText(added);
    m_tabWidget->removeTab(added);
    QScrollArea *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(newPage);
    m_tabWidget->insertTab(index, scroll, newTitle.isEmpty() ? pageTitle : newTitle);
    if (m_categoryList != nullptr && index < m_categoryList->count()) {
        QListWidgetItem *item = m_categoryList->item(index);
        if (item != nullptr) {
            item->setText(m_tabWidget->tabText(index));
        }
    }
    m_tabWidget->setCurrentIndex(index);
    // 批量写入的排队通知携带旧 generation，至此全部作废，不再覆盖恢复提示。
    ++m_restoreGeneration;
    if (m_saveStatusLabel != nullptr) {
        m_saveStatusLabel->setText(tr("✓ 已恢复「%1」默认值").arg(pageTitle));
    }
    if (m_saveStatusTimer != nullptr) {
        m_saveStatusTimer->start();
    }
}
