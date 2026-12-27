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
#include <QGridLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QDateTime>
#include <QSignalBlocker>

namespace app {

GeneralSettingsPage::GeneralSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                         app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
    // 车次字头都是 ASCII 码，按码位当下标，128 足够覆盖全部字头。
    m_trainTypeShowVec.resize(128);
}

QVector<bool> GeneralSettingsPage::visibleTrainTypes() const
{
    return m_trainTypeShowVec;
}

void GeneralSettingsPage::setTrainTypeVisible(char code, bool visible)
{
    const int index = static_cast<unsigned char>(code);
    if (index >= 0 && index < m_trainTypeShowVec.size()) {
        m_trainTypeShowVec[index] = visible;
    }
}

void GeneralSettingsPage::build(QTabWidget *tab)
{
    QWidget *widget = new QWidget;
    QVBoxLayout *vLayout = new QVBoxLayout;
    QVBoxLayout *vlayout1 = new QVBoxLayout;
    QCheckBox *cbAll = new QCheckBox(tr("全选"));
    QCheckBox *cbFuxingTrain = new QCheckBox(tr("复兴"));
    QCheckBox *cbZiNengTrain = new QCheckBox(tr("智能"));
    QCheckBox *cbDongGanTrain = new QCheckBox(tr("动感"));
    QCheckBox *cbGTrain = new QCheckBox(tr("G-高铁"));
    QCheckBox *cbDTrain = new QCheckBox(tr("D-动车"));
    QCheckBox *cbCTrain = new QCheckBox(tr("C-城际"));
    QCheckBox *cbZTrain = new QCheckBox(tr("Z-直快"));
    QCheckBox *cbTTrain = new QCheckBox(tr("T-特快"));
    QCheckBox *cbKTrain = new QCheckBox(tr("K-快速"));
    QCheckBox *cbOTrain = new QCheckBox(tr("其他"));
    // 新版车次编排新增的字头：X（350 以上）、S（市郊）、N（140 快速）、V（120 普速）、Y（旅游）。
    QCheckBox *cbXTrain = new QCheckBox(tr("X-新时速"));
    QCheckBox *cbSTrain = new QCheckBox(tr("S-市郊"));
    QCheckBox *cbNTrain = new QCheckBox(tr("N-快速"));
    QCheckBox *cbVTrain = new QCheckBox(tr("V-普速"));
    QCheckBox *cbYTrain = new QCheckBox(tr("Y-旅游"));
    // 15 个车型开关与字符键一一对应。按用户要求，本项筛选只作为本次运行的
    // 内存视图状态，不持久化（因此也不写任何配置键），仅修正三态同步与过滤逻辑。
    const QVector<QPair<QCheckBox *, char>> typeBoxes = {
        {cbFuxingTrain, '1'}, {cbZiNengTrain, '5'}, {cbDongGanTrain, 'd'},
        {cbGTrain, 'G'}, {cbDTrain, 'D'}, {cbCTrain, 'C'},
        {cbZTrain, 'Z'}, {cbTTrain, 'T'}, {cbKTrain, 'K'},
        {cbOTrain, 'O'}, {cbXTrain, 'X'}, {cbSTrain, 'S'},
        {cbNTrain, 'N'}, {cbVTrain, 'V'}, {cbYTrain, 'Y'},
    };
    auto syncAllState = [this, cbAll, typeBoxes]() {
        int checkedCount = 0;
        for (const auto &entry : typeBoxes) {
            if (entry.first->isChecked()) {
                ++checkedCount;
            }
        }
        const QSignalBlocker blocker(cbAll);
        cbAll->setTristate(true);
        cbAll->setCheckState(checkedCount == typeBoxes.size() ? Qt::Checked
                             : checkedCount == 0 ? Qt::Unchecked : Qt::PartiallyChecked);
    };
    for (const auto &entry : typeBoxes) {
        connect(entry.first, &QCheckBox::toggled, this, [=](bool checked) {
            setTrainTypeVisible(entry.second, checked);
            syncAllState();
        });
    }
    connect(cbAll, &QCheckBox::clicked, this, [=](bool checked) {
        for (const auto &entry : typeBoxes) {
            const QSignalBlocker blocker(entry.first);
            entry.first->setChecked(checked);
            setTrainTypeVisible(entry.second, checked);
        }
        syncAllState();
    });
    m_trainTypeShowVec.fill(true);
    for (const auto &entry : typeBoxes) {
        entry.first->setChecked(true);
    }
    syncAllState();
    // L63：全选 + 15 个车型改用 QGridLayout（首行 6 个，后续每行 5 个），窄窗不溢出。
    cbAll->setObjectName(QStringLiteral("trainTypeAllCb"));
    cbAll->setAccessibleName(tr("全选车型"));
    QGridLayout *typeGrid = new QGridLayout;
    typeGrid->setHorizontalSpacing(14);
    typeGrid->setVerticalSpacing(6);
    typeGrid->addWidget(cbAll, 0, 0);
    // 行布局按 6/5/5 排列：第 0 行放全选与前 5 个车型，其余 10 个分两行各 5 个。
    const QVector<QPoint> gridSlots = {
        QPoint(0, 1), QPoint(0, 2), QPoint(0, 3), QPoint(0, 4), QPoint(0, 5),
        QPoint(1, 0), QPoint(1, 1), QPoint(1, 2), QPoint(1, 3), QPoint(1, 4),
        QPoint(2, 0), QPoint(2, 1), QPoint(2, 2), QPoint(2, 3), QPoint(2, 4),
    };
    for (int i = 0; i < typeBoxes.size() && i < gridSlots.size(); ++i) {
        typeGrid->addWidget(typeBoxes.at(i).first, gridSlots.at(i).y(), gridSlots.at(i).x());
    }
    for (int col = 0; col < 6; ++col) {
        typeGrid->setColumnStretch(col, col == 5 ? 1 : 0);
    }
    vlayout1->addLayout(typeGrid);

    // 初值来自已装载的配置，不能在这里硬写 24，否则每次打开设置页都会把用户的选择覆盖掉。
    const ConfigData *configData = m_config;

    // 过滤同城站：12306 按城市查票时会把同城其它站的车次也混进结果
    // （查“北京”会返回北京南/北京西）。勾选后表格只显示站名与查询站名
    // 精确相等的车次；只影响显示，不改抢票选车的结果。
    QCheckBox *sameCityCb = new QCheckBox(tr("过滤同城站"));
    sameCityCb->setToolTip(tr("按城市查询时，12306 会返回同城其它车站的车次。\n"
                              "勾选后只显示出发站、到达站都与查询站名完全相同的车次；\n"
                              "仅影响余票表格显示，不影响抢票选车。"));
    sameCityCb->setChecked(configData->generalSetting.filterSameCityStation);
    connect(sameCityCb, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setValue(core::kSettingFilterSameCityStation, checked);
    });
    vlayout1->addWidget(sameCityCb);

    QLabel *label = new QLabel(tr("出发时间: "));
    QSpinBox *sbTime = new QSpinBox;
    sbTime->setKeyboardTracking(false); // #6：逐键提交会写配置并触发刷新
    sbTime->setMinimum(0);
    sbTime->setMaximum(23);
    QLabel *label1 = new QLabel(tr("点 - "));
    QSpinBox *sbTime1 = new QSpinBox;
    sbTime1->setKeyboardTracking(false);
    sbTime1->setMinimum(1);
    sbTime1->setMaximum(24);

    const int departStart = qBound(0, configData->generalSetting.startTimeRange1, 23);
    const int departEnd = qBound(departStart + 1, configData->generalSetting.startTimeRange2, 24);
    sbTime->setValue(departStart);
    sbTime1->setValue(departEnd);
    connect(sbTime, &QSpinBox::valueChanged, this, [this, sbTime1](int value) {
        if (value >= sbTime1->value()) {
            sbTime1->setValue(value + 1);
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingDepartureStartHour, value);
    });
    connect(sbTime1, &QSpinBox::valueChanged, this, [this, sbTime](int value) {
        if (value <= sbTime->value()) {
            sbTime->setValue(value - 1);
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingDepartureEndHour, value);
    });
    QLabel *label2 = new QLabel(tr("点"));
    label->setBuddy(sbTime);
    sbTime->setAccessibleName(tr("出发时间起始小时"));
    sbTime1->setAccessibleName(tr("出发时间截止小时"));
    QHBoxLayout *hLayout = new QHBoxLayout;
    hLayout->addWidget(label);
    hLayout->addWidget(sbTime);
    hLayout->addWidget(label1);
    hLayout->addWidget(sbTime1);
    hLayout->addWidget(label2);
    hLayout->addStretch();

    vlayout1->addLayout(hLayout);

    QGroupBox *group = new QGroupBox;
    group->setLayout(vlayout1);
    group->setTitle(tr("筛选"));
    vLayout->addWidget(group);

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
        _("预设3"),
        _("预设4"),
        _("预设5"),
        _("预设6"),
        _("预设7"),
        _("预设8"),
        _("预设9"),
        _("预设10")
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
