#include "app/views/dialogs/settings/generalsettingspage.h"

#include "app/services/theme.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/config/config_keys.h"
#include "core/domain/literals.h"
#include <QCheckBox>
#include <QLabel>
#include <QHBoxLayout>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>
#include <QComboBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QLineEdit>
#include <QPushButton>
#include <QDateTime>
#include <QSignalBlocker>

namespace app {

GeneralSettingsPage::GeneralSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                         app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void GeneralSettingsPage::build(QTabWidget *tab)
{
    QWidget *widget = new QWidget;
    QVBoxLayout *vLayout = new QVBoxLayout;

    // #12：主题切换单独成组，不混进筛选语义（用户要求移出筛选组）。
    // 写入 Appearance/Theme 并广播切换，由组合根调用 applyTheme 即时生效；
    // 初始化用 QSignalBlocker 防止回写配置。
    QLabel *themeLabel = new QLabel(tr("主题: "));
    QComboBox *themeCb = new QComboBox;
    themeCb->setObjectName(QStringLiteral("appearanceThemeCombo"));
    themeCb->setAccessibleName(tr("外观主题"));
    themeCb->setToolTip(tr("深色主题下整站切换为暗色配色；跟随系统按操作系统的颜色方案"));
    themeCb->addItem(tr("跟随系统"), QStringLiteral("system"));
    themeCb->addItem(tr("浅色"), QStringLiteral("light"));
    themeCb->addItem(tr("深色"), QStringLiteral("dark"));
    {
        const QString savedTheme = m_settings
                                       .value(app::theme::modeSettingKey(), QStringLiteral("light"))
                                       .value<QString>();
        const int themeIndex = themeCb->findData(
            app::theme::settingFromMode(app::theme::modeFromSetting(savedTheme)));
        const QSignalBlocker blocker(themeCb);
        themeCb->setCurrentIndex(themeIndex < 0 ? themeCb->findData(QStringLiteral("light")) : themeIndex);
    }
    connect(themeCb, &QComboBox::activated, this, [this](int index) {
        auto *box = qobject_cast<QComboBox *>(sender());
        if (box == nullptr || index < 0) {
            return;
        }
        const QString value = box->itemData(index).value<QString>();
        m_settings.setValue(app::theme::modeSettingKey(), value);
        emit appearanceThemeChanged(value);
    });
    themeLabel->setBuddy(themeCb);
    QHBoxLayout *themeRow = new QHBoxLayout;
    themeRow->addWidget(themeLabel);
    themeRow->addWidget(themeCb);
    themeRow->addStretch();
    QGroupBox *appearanceGroup = new QGroupBox(tr("外观"));
    appearanceGroup->setLayout(themeRow);
    vLayout->addWidget(appearanceGroup);

    // 匿名余票查询：只影响余票查询的 Cookie 作用域。开启后查询不携带登录态
    // Cookie，但仍带容器会话 JSESSIONID——完全匿名会被 302 到 error.html。
    core::ConfigService &setting = m_settings;
    QCheckBox *anonQueryCb = new QCheckBox(tr("匿名余票查询"));
    anonQueryCb->setToolTip(tr("开启后余票查询只携带站点会话 Cookie，不携带账号登录态；\n"
                              "不影响查询成功率，但部分账号相关的展示可能不同"));
    connect(anonQueryCb, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &store = m_settings;
        store.setValue(core::kQueryTicketAnonymousQuery, checked);
        // 只有用户把开关从关切到开才需要引导；初始化与关闭都不发请求。
        if (checked && !m_anonymousQueryEnabled) {
            emit anonymousQueryEnabled();
        }
        m_anonymousQueryEnabled = checked;
    });
    m_anonymousQueryEnabled = setting.value(core::kQueryTicketAnonymousQuery, false).value<bool>();
    anonQueryCb->setChecked(m_anonymousQueryEnabled);
    QGroupBox *queryGroup = new QGroupBox(tr("查询"));
    QVBoxLayout *queryLayout = new QVBoxLayout;
    queryLayout->addWidget(anonQueryCb);
    queryGroup->setLayout(queryLayout);
    vLayout->addWidget(queryGroup);

    QCheckBox *cb = new QCheckBox(tr("同步服务器时间"));
    connect(cb, &QCheckBox::toggled, this, [=] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingAutoSyncServerTime, checked);
    });
    bool checked = setting.value(core::kSettingAutoSyncServerTime, false).value<bool>();
    cb->setChecked(checked);
    QComboBox *timeServerCb = new QComboBox;
    QStringList timeServerList = {
                                   "ntp1.nim.ac.cn",
                                   "ntp2.nim.ac.cn",
                                   "ntp.tencent.com",
                                   "ntp1.tencent.com",
                                   "ntp3.tencent.com",
                                   "ntp4.tencent.com",
                                   "ntp5.tencent.com",
                                   "ntp.sjtu.edu.cn",
                                   "ntp.bupt.edu.cn",
                                   "ntp.ustc.edu.cn",
                                   "time.smg.gov.mo",
                                   "ntp.fudan.edu.cn",
    };
    timeServerCb->addItems(timeServerList);
    QString text = setting.value(core::kSettingTimeServer, _("ntp1.nim.ac.cn")).value<QString>();
    timeServerCb->setCurrentText(text);
    connect(timeServerCb, &QComboBox::currentTextChanged, this,
            [this](const QString& text)
            {
                core::ConfigService& setting = m_settings;
                setting.setValue(core::kSettingTimeServer, text);
                emit timeSyncRequested();
            });

    QGroupBox *groupBox = new QGroupBox(tr("时间同步"));
    timeServerCb->setAccessibleName(tr("时间服务器"));
    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->addWidget(cb);
    hlayout->addWidget(timeServerCb);
    hlayout->addStretch();
    QVBoxLayout *vLayout1 = new QVBoxLayout;
    vLayout1->addLayout(hlayout);
    groupBox->setLayout(vLayout1);

    vLayout->addWidget(groupBox);

    QCheckBox *promptMusicCb = new QCheckBox(tr("提示音乐"));
    QComboBox *musicListCb = new QComboBox;
    QStringList musicList = {
        _("预设1"),
        _("预设2"),
        _("预设3")
    };
    musicListCb->addItems(musicList);
    connect(musicListCb, &QComboBox::currentIndexChanged, this, [this] (int index) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingMusicIndex, index);
    });

    QCheckBox *customCb = new QCheckBox(tr("自定义"));
    customCb->setAccessibleName(tr("自定义提示音乐"));
    QLineEdit *customLe = new QLineEdit;
    customLe->setObjectName(QStringLiteral("customMusicPathEdit"));
    customLe->setReadOnly(true);
    customLe->setPlaceholderText(tr("未选择自定义音乐文件"));
    customLe->setToolTip(tr("当前保存的自定义提示音乐完整路径（只读）"));
    customLe->setAccessibleName(tr("自定义提示音乐路径"));
    QPushButton *customPb = new QPushButton(tr("选择"));
    customPb->setObjectName(QStringLiteral("customMusicChooseButton"));
    customPb->setAccessibleName(tr("选择自定义提示音乐文件"));
    QPushButton *clearCustomPb = new QPushButton(tr("清除"));
    clearCustomPb->setObjectName(QStringLiteral("customMusicClearButton"));
    clearCustomPb->setAccessibleName(tr("清除自定义提示音乐路径"));
    QLabel *customHint = new QLabel;
    customHint->setObjectName(QStringLiteral("settingsHint"));
    customHint->setWordWrap(true);
    QCheckBox *stopPlayCB = new QCheckBox(tr("10分钟后停止播放"));
    connect(stopPlayCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingStopAfterTime, checked);
    });
    connect(promptMusicCb, &QCheckBox::toggled, this, [this, musicListCb, stopPlayCB, customCb] (bool checked) {
        musicListCb->setEnabled(checked);
        stopPlayCB->setEnabled(checked);
        customCb->setEnabled(checked);
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingPlayMusic, checked);
    });

    checked = setting.value(core::kSettingPlayMusic, true).value<bool>();
    promptMusicCb->setChecked(checked);
    checked = setting.value(core::kSettingStopAfterTime, true).value<bool>();
    stopPlayCB->setChecked(checked);
    int index = setting.value(core::kSettingMusicIndex, 0).value<int>();
    musicListCb->setCurrentIndex(index);

    hlayout = new QHBoxLayout;
    hlayout->addWidget(promptMusicCb);
    hlayout->addWidget(musicListCb);
    hlayout->addStretch();
    vLayout->addLayout(hlayout);

    connect(customCb, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingCustomMusic, checked);
    });
    connect(customPb, &QPushButton::clicked, this, [=] () {
        // M27：修正 Qt 文件过滤器语法（原 "*.mp3 *.wav" 不是合法过滤器分组），
        // 且取消文件选择（返回空串）时必须保留已保存路径、绝不能写回空值。
        const QString fileName = QFileDialog::getOpenFileName(
            tab, tr("选择提示音乐文件"), QStringLiteral("./"),
            tr("音频文件 (*.mp3 *.wav);;MP3 文件 (*.mp3);;WAV 文件 (*.wav)"));
        if (fileName.isEmpty()) {
            return;
        }
        customLe->setText(fileName);
        customLe->setToolTip(fileName);
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingCustomMusicPath, fileName);
        // 用户显式挑选了自定义音乐，自动勾选“自定义”使其生效。
        customCb->setChecked(true);
    });
    connect(clearCustomPb, &QPushButton::clicked, this, [=] () {
        customLe->clear();
        customLe->setToolTip(tr("当前保存的自定义提示音乐完整路径（只读）"));
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingCustomMusicPath, QString());
    });
    checked = setting.value(core::kSettingCustomMusic, false).value<bool>();
    customCb->setChecked(checked);
    text = setting.value(core::kSettingCustomMusicPath, QString()).value<QString>();
    customLe->setText(text);
    if (!text.isEmpty()) {
        customLe->setToolTip(text);
    }

    // 统一推导自定义音乐区启用态与提示文案：
    // “不勾选自定义先点选择”的说明仅在提示音乐总开关关闭时出现；开启总开关后未勾选自定义也可先选文件。
    const auto refreshCustomMusicUi = [=]() {
        const bool playMusic = promptMusicCb->isChecked();
        const bool custom = customCb->isChecked();
        customLe->setEnabled(true);
        customPb->setEnabled(playMusic);
        clearCustomPb->setEnabled(!customLe->text().isEmpty());
        if (!playMusic) {
            customPb->setToolTip(tr("请先勾选“播放提示音乐”开启总开关，再选择自定义音乐"));
            customHint->setText(tr("提示音乐总开关未开启：请先勾选上方“播放提示音乐”；开启后即使不勾选“自定义”也可先点“选择”。"));
        } else if (!custom) {
            customPb->setToolTip(tr("可先点“选择”挑选音乐文件，勾选“自定义”后生效"));
            customHint->setText(tr("可先点“选择”挑选音乐文件（选择后自动勾选“自定义”）；取消选择不会清空已保存路径。"));
        } else {
            customPb->setToolTip(tr("重新选择自定义提示音乐文件（.mp3 / .wav）"));
            customHint->setText(tr("更改即时生效；点“清除”可移除已保存的自定义音乐路径（不影响预设铃声）。"));
        }
    };
    connect(promptMusicCb, &QCheckBox::toggled, this, [refreshCustomMusicUi](bool) { refreshCustomMusicUi(); });
    connect(customCb, &QCheckBox::toggled, this, [refreshCustomMusicUi](bool) { refreshCustomMusicUi(); });
    connect(customLe, &QLineEdit::textChanged, this, [refreshCustomMusicUi](const QString &) { refreshCustomMusicUi(); });
    refreshCustomMusicUi();

    hlayout = new QHBoxLayout;
    hlayout->addWidget(customCb);
    hlayout->addWidget(customLe);
    hlayout->addWidget(customPb);
    hlayout->addWidget(clearCustomPb);
    hlayout->addStretch();
    vLayout->addLayout(hlayout);
    vLayout->addWidget(customHint);
    vLayout->addWidget(stopPlayCB);


    vLayout->addStretch();

    widget->setLayout(vLayout);

    tab->addTab(widget, tr("一般设置"));
}

} // namespace app
