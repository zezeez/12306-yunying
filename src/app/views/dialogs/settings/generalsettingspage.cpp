#include "app/views/dialogs/settings/generalsettingspage.h"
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
#include <QSpinBox>
#include <QDateTime>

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
    QHBoxLayout *hLayout = new QHBoxLayout;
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
    connect(cbOTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('O', checked);
    });
    connect(cbXTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('X', checked);
    });
    connect(cbSTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('S', checked);
    });
    connect(cbNTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('N', checked);
    });
    connect(cbVTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('V', checked);
    });
    connect(cbYTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('Y', checked);
    });
    connect(cbKTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('K', checked);
    });
    connect(cbTTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('T', checked);
    });
    connect(cbZTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('Z', checked);
    });
    connect(cbCTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('C', checked);
    });
    connect(cbDTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('D', checked);
    });
    connect(cbGTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('G', checked);
    });
    connect(cbZiNengTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('5', checked);
    });
    connect(cbFuxingTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('1', checked);
    });
    connect(cbDongGanTrain, &QCheckBox::toggled, this, [=](bool checked) {
        setTrainTypeVisible('d', checked);
    });
    connect(cbAll, &QCheckBox::toggled, this, [=](bool checked) {
        cbFuxingTrain->setChecked(checked);
        cbZiNengTrain->setChecked(checked);
        cbDongGanTrain->setChecked(checked);
        cbGTrain->setChecked(checked);
        cbDTrain->setChecked(checked);
        cbCTrain->setChecked(checked);
        cbZTrain->setChecked(checked);
        cbTTrain->setChecked(checked);
        cbKTrain->setChecked(checked);
        cbOTrain->setChecked(checked);
        cbXTrain->setChecked(checked);
        cbSTrain->setChecked(checked);
        cbNTrain->setChecked(checked);
        cbVTrain->setChecked(checked);
        cbYTrain->setChecked(checked);
    });
    cbAll->setChecked(true);
    hLayout->addWidget(cbAll);
    hLayout->addWidget(cbFuxingTrain);
    hLayout->addWidget(cbZiNengTrain);
    hLayout->addWidget(cbDongGanTrain);
    hLayout->addWidget(cbGTrain);
    hLayout->addWidget(cbDTrain);
    hLayout->addWidget(cbCTrain);
    hLayout->addWidget(cbZTrain);
    hLayout->addWidget(cbTTrain);
    hLayout->addWidget(cbKTrain);
    hLayout->addWidget(cbOTrain);
    hLayout->setSpacing(10);
    //hLayout->setMargin(5);
    hLayout->addStretch(1);
    vlayout1->addLayout(hLayout);

    // 新增字头单独一行，避免十几个复选框挤在同一行。
    QHBoxLayout *hLayout2 = new QHBoxLayout;
    hLayout2->addWidget(cbXTrain);
    hLayout2->addWidget(cbSTrain);
    hLayout2->addWidget(cbNTrain);
    hLayout2->addWidget(cbVTrain);
    hLayout2->addWidget(cbYTrain);
    hLayout2->setSpacing(10);
    hLayout2->addStretch(1);
    vlayout1->addLayout(hLayout2);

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
    hLayout = new QHBoxLayout;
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

    QGroupBox *groupBox = new QGroupBox;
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
    QLineEdit *customLe = new QLineEdit;
    QPushButton *customPb = new QPushButton(tr("选择..."));
    QCheckBox *stopPlayCB = new QCheckBox(tr("10分钟后停止播放"));
    connect(stopPlayCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingStopAfterTime, checked);
    });
    connect(promptMusicCb, &QCheckBox::toggled, this, [=] (bool checked) {
        musicListCb->setEnabled(checked);
        stopPlayCB->setEnabled(checked);
        customCb->setEnabled(checked);
        customPb->setEnabled(checked && customCb->isChecked());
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

    connect(customCb, &QCheckBox::toggled, this, [=] (bool checked) {
        customPb->setEnabled(checked && promptMusicCb->isChecked());
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingCustomMusic, checked);
    });
    connect(customPb, &QPushButton::clicked, this, [=] () {
        QString fileName = QFileDialog::getOpenFileName(tab,
                                                tr("打开文件"), "./", tr("*.mp3 *.wav"));
        customLe->setText(fileName);
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingCustomMusicPath, fileName);
    });
    customLe->setEnabled(false);
    checked = setting.value(core::kSettingCustomMusic, false).value<bool>();
    customCb->setChecked(checked);
    text = setting.value(core::kSettingCustomMusicPath, QString()).value<QString>();
    customLe->setText(text);

    hlayout = new QHBoxLayout;
    hlayout->addWidget(customCb);
    hlayout->addWidget(customLe);
    hlayout->addWidget(customPb);
    hlayout->addStretch();
    vLayout->addLayout(hlayout);
    vLayout->addWidget(stopPlayCB);


    vLayout->addStretch();

    widget->setLayout(vLayout);

    tab->addTab(widget, tr("一般设置"));
}

} // namespace app
