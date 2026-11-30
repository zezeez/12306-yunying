#include "app/ui/dialog/settingdialog.h"
#include "core/data/candidate_end_minutes.h"
#include "core/data/config_keys.h"
#include "core/data/config_store.h"
#include "core/domain/literals.h"
#include "core/data/appdata.h"
#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QTabWidget>
#include <QCheckBox>
#include <QGroupBox>
#include <QTimeEdit>
#include <QComboBox>
#include <QSpinBox>
#include <QRadioButton>
#include <QLineEdit>
#include <QButtonGroup>
#include <QTimer>
#include <QFileDialog>
#include <QJsonDocument>
#include "net/nethelper.h"
#include "net/supportclient.h"
#include "net/netevents.h"
#include "lib/sm4/include/sm4.h"
#include "12306.h"
#include "app/ui/widget/completeedit.h"
#include "app/ui/widget/customlabel.h"


SettingDialog::SettingDialog(NetHelper *nh, QWidget *parent) :
    QDialog(parent), nh(nh)
{
    trainTypeShowVec.resize(128);
}

SettingDialog::~SettingDialog()
{
}

void SettingDialog::commonSetting(QTabWidget *tab)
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
    connect(cbOTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['O'] = state;
    });
    connect(cbXTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['X'] = state;
    });
    connect(cbSTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['S'] = state;
    });
    connect(cbNTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['N'] = state;
    });
    connect(cbVTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['V'] = state;
    });
    connect(cbYTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['Y'] = state;
    });
    connect(cbKTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['K'] = state;
    });
    connect(cbTTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['T'] = state;
    });
    connect(cbZTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['Z'] = state;
    });
    connect(cbCTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['C'] = state;
    });
    connect(cbDTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['D'] = state;
    });
    connect(cbGTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['G'] = state;
    });
    connect(cbZiNengTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['5'] = state;
    });
    connect(cbFuxingTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['1'] = state;
    });
    connect(cbDongGanTrain, &QCheckBox::stateChanged, this, [=](int state) {
        trainTypeShowVec['d'] = state;
    });
    connect(cbAll, &QCheckBox::stateChanged, this, [=](int state) {
        cbFuxingTrain->setChecked(state);
        cbZiNengTrain->setChecked(state);
        cbDongGanTrain->setChecked(state);
        cbGTrain->setChecked(state);
        cbDTrain->setChecked(state);
        cbCTrain->setChecked(state);
        cbZTrain->setChecked(state);
        cbTTrain->setChecked(state);
        cbKTrain->setChecked(state);
        cbOTrain->setChecked(state);
        cbXTrain->setChecked(state);
        cbSTrain->setChecked(state);
        cbNTrain->setChecked(state);
        cbVTrain->setChecked(state);
        cbYTrain->setChecked(state);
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
    QLabel *label = new QLabel(tr("出发时间: "));
    QSpinBox *sbTime = new QSpinBox;
    sbTime->setMinimum(0);
    sbTime->setMaximum(23);
    QLabel *label1 = new QLabel(tr("点 - "));
    QSpinBox *sbTime1 = new QSpinBox;
    sbTime1->setMinimum(1);
    sbTime1->setMaximum(24);
    // 初值来自已装载的配置，不能在这里硬写 24，否则每次打开设置页都会把用户的选择覆盖掉。
    ConfigData *configData = &AppConfig::instance().data();
    const int departStart = qBound(0, configData->generalSetting.startTimeRange1, 23);
    const int departEnd = qBound(departStart + 1, configData->generalSetting.startTimeRange2, 24);
    sbTime->setValue(departStart);
    sbTime1->setValue(departEnd);
    configData->generalSetting.startTimeRange1 = departStart;
    configData->generalSetting.startTimeRange2 = departEnd;
    connect(sbTime, &QSpinBox::valueChanged, this, [sbTime1](int value) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.startTimeRange1 = value;
        if (value >= sbTime1->value()) {
            sbTime1->setValue(value + 1);
        }
        core::ConfigStore setting;
        setting.setValue(core::kSettingDepartureStartHour, value);
    });
    connect(sbTime1, &QSpinBox::valueChanged, this, [sbTime](int value) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.startTimeRange2 = value;
        if (value <= sbTime->value()) {
            sbTime->setValue(value - 1);
        }
        core::ConfigStore setting;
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

    core::ConfigStore setting;
    QCheckBox *cb = new QCheckBox(tr("同步服务器时间"));
    connect(cb, &QCheckBox::toggled, this, [=] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.autoSyncServerTime = checked;
        core::ConfigStore setting;
        setting.setValue(core::kSettingAutoSyncServerTime, checked);
    });
    bool checked = setting.value(core::kSettingAutoSyncServerTime, true).value<bool>();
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
    configData->generalSetting.timeServer = text;
    connect(timeServerCb, &QComboBox::currentTextChanged, this, [this](QString text) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.timeServer = text;
        core::ConfigStore setting;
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
    connect(musicListCb, &QComboBox::currentIndexChanged, this, [] (int index) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.musicPath = _("music/preset%1.mp3").arg(index);
        core::ConfigStore setting;
        setting.setValue(core::kSettingMusicIndex, index);
    });

    QCheckBox *customCb = new QCheckBox(tr("自定义"));
    QLineEdit *customLe = new QLineEdit;
    QPushButton *customPb = new QPushButton(tr("选择..."));
    QCheckBox *stopPlayCB = new QCheckBox(tr("10分钟后停止播放"));
    connect(stopPlayCB, &QCheckBox::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.stopAfterTime = checked;
        core::ConfigStore setting;
        setting.setValue(core::kSettingStopAfterTime, checked);
    });
    connect(promptMusicCb, &QCheckBox::toggled, this, [=] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.playMusic = checked;
        musicListCb->setEnabled(checked);
        stopPlayCB->setEnabled(checked);
        customCb->setEnabled(checked);
        customPb->setEnabled(checked && customCb->isChecked());
        core::ConfigStore setting;
        setting.setValue(core::kSettingPlayMusic, checked);
    });

    checked = setting.value(core::kSettingPlayMusic, true).value<bool>();
    promptMusicCb->setChecked(checked);
    checked = setting.value(core::kSettingStopAfterTime, true).value<bool>();
    stopPlayCB->setChecked(checked);
    int index = setting.value(core::kSettingMusicIndex, 0).value<int>();
    musicListCb->setCurrentIndex(index);
    configData->generalSetting.musicPath = _("music/preset%1.mp3").arg(index);

    hlayout = new QHBoxLayout;
    hlayout->addWidget(promptMusicCb);
    hlayout->addWidget(musicListCb);
    hlayout->addStretch();
    vLayout->addLayout(hlayout);

    connect(customCb, &QCheckBox::toggled, this, [=] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.customMusic = checked;
        customPb->setEnabled(checked && promptMusicCb->isChecked());
        core::ConfigStore setting;
        setting.setValue(core::kSettingCustomMusic, checked);
    });
    connect(customPb, &QPushButton::clicked, this, [=] () {
        ConfigData *configData = &AppConfig::instance().data();
        QString fileName = QFileDialog::getOpenFileName(this,
                                                tr("打开文件"), "./", tr("*.mp3 *.wav"));
        customLe->setText(fileName);
        configData->generalSetting.customMusicPath = fileName;
        core::ConfigStore setting;
        setting.setValue(core::kSettingCustomMusicPath, fileName);
    });
    customLe->setEnabled(false);
    checked = setting.value(core::kSettingCustomMusic, false).value<bool>();
    customCb->setChecked(checked);
    text = setting.value(core::kSettingCustomMusicPath, _("")).value<QString>();
    customLe->setText(text);
    configData->generalSetting.customMusicPath = text;

    hlayout = new QHBoxLayout;
    hlayout->addWidget(customCb);
    hlayout->addWidget(customLe);
    hlayout->addWidget(customPb);
    hlayout->addStretch();
    vLayout->addLayout(hlayout);
    vLayout->addWidget(stopPlayCB);

#ifdef HAS_CDN
    cdnCb = new QCheckBox(tr("启用CDN"));
    checked = setting.value(core::kSettingCdnEnable, false).value<bool>();
    cdnCb->setChecked(checked);
    connect(cdnCb, &QCheckBox::toggled, this, [=] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->generalSetting.cdnEnable = checked;
        core::ConfigStore setting;
        setting.setValue(core::kSettingCdnEnable, checked);
        if (checked && nh->cdn.getCurCdn().isEmpty()) {
            NetHelper *net = nh;
            net->post([net]() { net->support()->getCdn(); });
        }
    });
    configData->generalSetting.cdnEnable = checked;
    vLayout->addWidget(cdnCb);
#endif

    vLayout->addStretch();

    widget->setLayout(vLayout);

    tab->addTab(widget, tr("一般设置"));
}

void SettingDialog::grabTicketSetting(QTabWidget *tab)
{
    QWidget *widget = new QWidget;
    //QHBoxLayout *hLayout = new QHBoxLayout;
    //QVBoxLayout *vLayout = new QVBoxLayout;
    core::ConfigStore setting;
    QStringList dates;
    ConfigData *configData = &AppConfig::instance().data();
    //QGridLayout *gLayout = new QGridLayout;
    QCheckBox *grabTicketCB = new QCheckBox(tr("定时抢票"));
    QComboBox *cbox = new QComboBox;
    QDate curDate = QDate::currentDate();
    for (int i = 0; i < 5; i++) {
        dates.append(curDate.addDays(i).toString(_("MM-dd")));
    }
    cbox->addItems(dates);
    QString text = setting.value(core::kGrabSettingGrabTicketDate, 0).value<QString>();
    connect(cbox, &QComboBox::currentTextChanged, this, [] (QString text) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabTicketDate = text;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabTicketDate, text);
    });
    cbox->setCurrentText(text);
    QTimeEdit *timeEdit = new QTimeEdit;
    connect(grabTicketCB, &QCheckBox::toggled, this, [=] (bool checked) {
        timeEdit->setEnabled(checked);
        cbox->setEnabled(checked);
        AppConfig::instance().data().grabSetting.fixedTimeGrab = checked;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabFixedTime, checked);
    });
    connect(timeEdit, &QTimeEdit::timeChanged, this, [=] (QTime time) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabTicketHour = time.hour();
        configData->grabSetting.grabTicketMinute = time.minute();
        configData->grabSetting.grabTicketSecond = time.second();
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabTicketTime, time.toString(_("hh:mm:ss")));
    });
    QString timeStr = setting.value(core::kGrabSettingGrabTicketTime, _("")).value<QString>();
    QTime setTime = QTime::fromString(timeStr, _("hh:mm:ss"));
    QTime curTime = QTime::currentTime();
    if (!setTime.isValid()) {
        timeEdit->setTime(curTime.addSecs(3600));
    } else {
        if (cbox->currentIndex() == 0 && setTime < curTime) {
            cbox->setCurrentIndex(1);
        } else {
            timeEdit->setTime(setTime);
        }
    }

    bool checked = setting.value(core::kGrabSettingGrabFixedTime, false).value<bool>();
    grabTicketCB->setChecked(checked);
    configData->grabSetting.fixedTimeGrab = checked;
    cbox->setEnabled(checked);
    timeEdit->setEnabled(checked);
    timeEdit->setDisplayFormat(_("hh:mm:ss"));
    QVBoxLayout *vlayout = new QVBoxLayout;
    QVBoxLayout *vlayout1 = new QVBoxLayout;
    QHBoxLayout *hlayout = new QHBoxLayout;
    QHBoxLayout *hlayout1 = new QHBoxLayout;
    hlayout->addWidget(grabTicketCB);
    hlayout->addWidget(cbox);
    hlayout->addWidget(timeEdit);
    hlayout->addStretch();
    vlayout1->addLayout(hlayout);

    QCheckBox *cb = new QCheckBox(tr("自动冻结"));
    cb->setToolTip(tr("为防止频繁的无效提交，遇到订单提交失败时（缓存或其它原因）\n"
                      "冻结该车次在指定的时间内不再提交，谨慎关闭这项功能"));
    QSpinBox *sbox = new QSpinBox;
    sbox->setMinimum(30);
    sbox->setMaximum(3600);
    connect(sbox, &QSpinBox::valueChanged, this, [] (int value) {
        AppConfig::instance().data().grabSetting.frozenSeconds = value;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingFrozenSeconds, value);
    });
    int secs = setting.value(core::kGrabSettingFrozenSeconds, 120).value<int>();
    sbox->setValue(secs);
    sbox->setEnabled(checked);
    connect(cb, &QCheckBox::toggled, this, [sbox] (bool checked) {
        AppConfig::instance().data().grabSetting.autoFrozenTrain = checked;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingAutoFrozenTrain, checked);
        sbox->setEnabled(checked);
    });
    checked = setting.value(core::kGrabSettingAutoFrozenTrain, true).value<bool>();
    cb->setChecked(checked);
    hlayout = new QHBoxLayout;
    hlayout->addWidget(cb);
    hlayout->addWidget(sbox);
    QLabel *label = new QLabel;
    label->setText(tr("秒"));
    hlayout->addWidget(label);
    hlayout->addStretch();
    vlayout1->addLayout(hlayout);

    cb = new QCheckBox(tr("无票时自动查询沿途车站"));
    cb->setToolTip(tr("中间车站有票时则提示"));
    connect(cb, &QCheckBox::toggled, this, [] (bool checked) {
        AppConfig::instance().data().grabSetting.queryMidStation = checked;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingQueryMidStation, checked);
    });
    checked = setting.value(core::kGrabSettingQueryMidStation, false).value<bool>();
    cb->setChecked(checked);
    vlayout1->addWidget(cb);

    hlayout1->addLayout(vlayout1);
    vlayout1 = new QVBoxLayout;
    hlayout = new QHBoxLayout;
    cb = new QCheckBox(tr("学生票"));
    cb->setToolTip(tr("如果乘车人是学生，则购买学生票"));
    connect(cb, &QCheckBox::toggled, this, [] (bool checked) {
        AppConfig::instance().data().grabSetting.isStudent = checked;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingIsStudent, checked);
    });
    checked = setting.value(core::kGrabSettingIsStudent, false).value<bool>();
    cb->setChecked(checked);
    hlayout->addWidget(cb);
    vlayout1->addLayout(hlayout);
    vlayout1->addStretch();
    hlayout1->addLayout(vlayout1);
    hlayout1->addStretch();
    vlayout->addLayout(hlayout1);
    vlayout->addStretch();

    QButtonGroup *btnGroup = new QButtonGroup;
    QGroupBox *gbox = new QGroupBox(tr("刷票模式"));
    vlayout1 = new QVBoxLayout;
    shortRb = new QRadioButton(tr("默认模式(3秒)"));
    connect(shortRb, &QRadioButton::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabMode = ESHORTINTERVAL;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabShort, checked);
    });
    checked = setting.value(core::kGrabSettingGrabShort, true).value<bool>();
    shortRb->setChecked(checked);
    vlayout1->addWidget(shortRb);
    btnGroup->addButton(shortRb);

    /*rb = new QRadioButton(tr("长间隔模式(30秒)"));
    connect(rb, &QRadioButton::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabMode = ELONGINTERVAL;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabLong, checked);
    });
    checked = setting.value(core::kGrabSettingGrabLong, false).value<bool>();
    rb->setChecked(checked);
    vlayout1->addWidget(rb);
    rb = new QRadioButton(tr("长短交叉模式(5次短间隔+1次长间隔)"));
    connect(rb, &QRadioButton::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabMode = ESHORTANDLONG;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabShortLong, checked);
    });
    checked = setting.value(core::kGrabSettingGrabShortLong, true).value<bool>();
    rb->setChecked(checked);
    vlayout1->addWidget(rb);*/
    randomRb = new QRadioButton(tr("随机模式(2-6之间随机)"));
    connect(randomRb, &QRadioButton::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabMode = ERANDOM;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabRandom, checked);
    });
    checked = setting.value(core::kGrabSettingGrabRandom, false).value<bool>();
    randomRb->setChecked(checked);
    vlayout1->addWidget(randomRb);
    btnGroup->addButton(randomRb);

    fixTimeRb = new QRadioButton(tr("定时抢票模式(间隔1秒超过15秒之后切换默认模式)"));
    connect(fixTimeRb, &QRadioButton::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabMode = EFIXEDTIME;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabFixedTime, checked);
    });
    checked = setting.value(core::kGrabSettingGrabFixedTime, false).value<bool>();
    fixTimeRb->setChecked(checked);
    vlayout1->addWidget(fixTimeRb);
    btnGroup->addButton(fixTimeRb);

    sbox = new QSpinBox;
    customRb = new QRadioButton(tr("自定义(秒)"));
    connect(customRb, &QRadioButton::toggled, this, [sbox] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabMode = ECUSTOM;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabCustom, checked);
        sbox->setEnabled(checked);
    });
    checked = setting.value(core::kGrabSettingGrabCustom, false).value<bool>();
    customRb->setChecked(checked);
    //vlayout1->addWidget(rb);
    btnGroup->addButton(customRb);

    sbox->setMinimum(1);
    sbox->setMaximum(3600);
    connect(sbox, &QSpinBox::valueChanged, this, [] (int value) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->grabSetting.grabIntervalSeconds = value;
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingGrabSeconds, value);
    });

    secs = setting.value(core::kGrabSettingGrabSeconds, 3).value<int>();
    configData->grabSetting.grabIntervalSeconds = secs;
    sbox->setValue(secs);
    sbox->setEnabled(checked);
    hlayout1 = new QHBoxLayout;
    hlayout1->addWidget(customRb);
    hlayout1->addWidget(sbox);
    hlayout1->addStretch();
    vlayout1->addLayout(hlayout1);
    QCheckBox *acceptNewTrainCB = new QCheckBox(tr("接受增开列车"));

    QSpinBox *sbox1 = new QSpinBox;
    sbox1->setMinimum(0);
    sbox1->setMaximum(23);
    label = new QLabel(tr("点 - "));
    QSpinBox *sbox2 = new QSpinBox;
    sbox2->setMinimum(1);
    sbox2->setMaximum(24);
    QLabel *label2 = new QLabel(tr("点"));
    connect(sbox1, &QSpinBox::valueChanged, this, [sbox2] (int value) {
        core::ConfigStore setting;
        ConfigData *configData = &AppConfig::instance().data();
        if (value >= configData->grabSetting.newTrainEndHour) {
            sbox2->setValue(value + 1);
            setting.setValue(core::kGrabSettingNewTrainEndHour, value + 1);
        }
        configData->grabSetting.newTrainStartHour = value;
        setting.setValue(core::kGrabSettingNewTrainStartHour, value);
    });
    int hour = setting.value(core::kGrabSettingNewTrainStartHour, 0).value<int>();
    sbox1->setValue(hour);
    connect(sbox2, &QSpinBox::valueChanged, this, [sbox1] (int value) {
        core::ConfigStore setting;
        ConfigData *configData = &AppConfig::instance().data();
        if (value <= configData->grabSetting.newTrainStartHour) {
            sbox1->setValue(value - 1);
            setting.setValue(core::kGrabSettingNewTrainStartHour, value - 1);
        }
        configData->grabSetting.newTrainEndHour = value;
        setting.setValue(core::kGrabSettingNewTrainEndHour, value);
    });
    hour = setting.value(core::kGrabSettingNewTrainEndHour, 24).value<int>();
    sbox2->setValue(hour);

    connect(acceptNewTrainCB, &QCheckBox::toggled, this, [=] (bool checked) {
        // 抢票流程读的是 grabSetting.acceptNewTrain，候选流程读 candidateSetting，
        // 两个开关分别持久化到各自的键。
        AppConfig::instance().data().grabSetting.acceptNewTrain = checked;
        sbox1->setEnabled(checked);
        sbox2->setEnabled(checked);
        core::ConfigStore setting;
        setting.setValue(core::kGrabSettingAcceptNewTrain, checked);
    });
    checked = setting.value(core::kGrabSettingAcceptNewTrain, false).value<bool>();
    acceptNewTrainCB->setChecked(checked);

    hlayout1 = new QHBoxLayout;
    hlayout1->addWidget(acceptNewTrainCB);
    hlayout1->addWidget(sbox1);
    hlayout1->addWidget(label);
    hlayout1->addWidget(sbox2);
    hlayout1->addWidget(label2);
    hlayout1->addStretch();
    vlayout1->addLayout(hlayout1);
    gbox->setLayout(vlayout1);
    vlayout->addWidget(gbox);
    widget->setLayout(vlayout);
    tab->addTab(widget, tr("抢票设置"));
}

void SettingDialog::closeCandidate()
{
    candidateCB->setChecked(false);
}

void SettingDialog::candidateSetting(QTabWidget *tab)
{
    core::ConfigStore setting;
    QGroupBox *groupBox = new QGroupBox;
    QVBoxLayout *vlayout = new QVBoxLayout;
    QHBoxLayout *hlayout = new QHBoxLayout;
    candidateCB = new QCheckBox(tr("候补购票"));

    QCheckBox *onlyCandidateCB = new QCheckBox(tr("只候补不购票"));
    connect(onlyCandidateCB, &QCheckBox::toggled, this, [=] (bool checked) {
        AppConfig::instance().data().candidateSetting.onlyCandidate = checked;
        core::ConfigStore setting;
        setting.setValue(core::kCandidateSettingOnlyCandidate, checked);
    });
    bool checked = setting.value(core::kCandidateSettingOnlyCandidate, false).value<bool>();
    onlyCandidateCB->setChecked(checked);
    QCheckBox *prioCandidateCB = new QCheckBox(tr("优先候补"));
    connect(prioCandidateCB, &QCheckBox::toggled, this, [] (bool checked) {
        AppConfig::instance().data().candidateSetting.prioCandidate = checked;
        core::ConfigStore setting;
        setting.setValue(core::kCandidateSettingPrioCandidate, checked);
    });
    checked = setting.value(core::kCandidateSettingPrioCandidate, false).value<bool>();
    prioCandidateCB->setChecked(checked);
    QCheckBox *forceCandidateCB = new QCheckBox(tr("强制候补"));
    connect(forceCandidateCB, &QCheckBox::toggled, this, [] (bool checked) {
        AppConfig::instance().data().candidateSetting.forceCandidate = checked;
        core::ConfigStore setting;
        setting.setValue(core::kCandidateSettingForceCandidate, checked);
    });
    checked = setting.value(core::kCandidateSettingForceCandidate, false).value<bool>();
    forceCandidateCB->setChecked(checked);
    forceCandidateCB->setToolTip(tr("即使有票也强制提交候补，可能导致订单失败，谨慎使用"));
    QCheckBox *noSeatCB = new QCheckBox(tr("接受无座"));
    connect(noSeatCB, &QCheckBox::toggled, this, [] (bool checked) {
        AppConfig::instance().data().candidateSetting.acceptNoSeat = checked;
        core::ConfigStore setting;
        setting.setValue(core::kCandidateSettingAcceptNoSeat, checked);
    });
    checked = setting.value(core::kCandidateSettingAcceptNoSeat, false).value<bool>();
    noSeatCB->setChecked(checked);
    QCheckBox *acceptNewTrainCB = new QCheckBox(tr("接受增开列车"));

    QSpinBox *sbox1 = new QSpinBox;
    sbox1->setMinimum(0);
    sbox1->setMaximum(23);
    QLabel *label = new QLabel(tr("点 - "));
    QSpinBox *sbox2 = new QSpinBox;
    sbox2->setMinimum(1);
    sbox2->setMaximum(24);
    QLabel *label2 = new QLabel(tr("点"));
    connect(sbox1, &QSpinBox::valueChanged, this, [sbox2] (int value) {
        core::ConfigStore setting;
        ConfigData *configData = &AppConfig::instance().data();
        if (value >= configData->candidateSetting.extraCandidateEndHour) {
            sbox2->setValue(value + 1);
            setting.setValue(core::kCandidateSettingExtraEndHour, value + 1);
        }
        configData->candidateSetting.extraCandidateStartHour = value;
        setting.setValue(core::kCandidateSettingExtraStartHour, value);
    });

    connect(sbox2, &QSpinBox::valueChanged, this, [sbox1] (int value) {
        core::ConfigStore setting;
        ConfigData *configData = &AppConfig::instance().data();
        if (value <= configData->candidateSetting.extraCandidateStartHour) {
            sbox1->setValue(value - 1);
            setting.setValue(core::kCandidateSettingExtraStartHour, value - 1);
        }
        configData->candidateSetting.extraCandidateEndHour = value;
        setting.setValue(core::kCandidateSettingExtraEndHour, value);
    });
    int hour = setting.value(core::kCandidateSettingExtraEndHour, 1).value<int>();
    sbox2->setValue(hour);
    hour = setting.value(core::kCandidateSettingExtraStartHour, 0).value<int>();
    sbox1->setValue(hour);

    connect(acceptNewTrainCB, &QCheckBox::toggled, this, [=] (bool checked) {
        AppConfig::instance().data().candidateSetting.acceptNewTrain = checked;
        sbox1->setEnabled(checked && candidateCB->isChecked());
        sbox2->setEnabled(checked && candidateCB->isChecked());
        core::ConfigStore setting;
        setting.setValue(core::kCandidateSettingAcceptNewTrain, checked);
    });

    QCheckBox *extraCandidateDateCB = new QCheckBox(tr("额外的候补日期："));
    QDateEdit *extraCandidateDate = new QDateEdit;
    QDate curDate = QDate::currentDate();
    QDate setDate;
    extraCandidateDate->setDisplayFormat(_("yyyy-MM-dd"));
    extraCandidateDate->setDateRange(curDate, curDate.addDays(14));
    connect(extraCandidateDate, &QDateEdit::dateChanged, this, [] (QDate date) {
        core::ConfigStore setting;
        QString s = date.toString(_("yyyy-MM-dd"));
        AppConfig::instance().data().candidateSetting.extraCandidateDate = s;
        setting.setValue(core::kCandidateSettingExtraDate, s);
    });
    QString extra_date = setting.value(core::kCandidateSettingExtraDate, curDate.toString(_("yyyy-MM-dd"))).value<QString>();
    setDate = QDate::fromString(extra_date, _("yyyy-MM-dd"));
    if (!setDate.isValid() || setDate < curDate) {
        extraCandidateDate->setDate(curDate);
    } else {
        extraCandidateDate->setDate(setDate);
    }

    connect(extraCandidateDateCB, &QCheckBox::toggled, this, [=] (bool checked) {
        core::ConfigStore setting;
        extraCandidateDate->setEnabled(checked && candidateCB->isChecked());
        AppConfig::instance().data().candidateSetting.extraCandidateDateEn = checked;
        setting.setValue(core::kCandidateSettingExtraDateEn, checked);
    });
    checked = setting.value(core::kCandidateSettingExtraDateEn, false).value<bool>();
    extraCandidateDateCB->setChecked(checked);
    //extraCandidateDate->setEnabled(false);
    QCheckBox *extraCandidateDateCB2 = new QCheckBox(tr("额外的候补日期："));
    QDateEdit *extraCandidateDate2 = new QDateEdit;
    extraCandidateDate2->setDisplayFormat(_("yyyy-MM-dd"));
    extraCandidateDate2->setDateRange(curDate, curDate.addDays(14));
    connect(extraCandidateDate2, &QDateEdit::dateChanged, this, [] (QDate date) {
        core::ConfigStore setting;
        QString s = date.toString(_("yyyy-MM-dd"));
        AppConfig::instance().data().candidateSetting.extraCandidateDate2 = s;
        setting.setValue(core::kCandidateSettingExtraDate2, s);
    });
    extra_date = setting.value(core::kCandidateSettingExtraDate2, curDate.toString(_("yyyy-MM-dd"))).value<QString>();
    setDate = QDate::fromString(extra_date, _("yyyy-MM-dd"));
    if (!setDate.isValid() || setDate < curDate) {
        extraCandidateDate2->setDate(curDate.addDays(1));
    } else {
        extraCandidateDate2->setDate(setDate);
    }

    connect(extraCandidateDateCB2, &QCheckBox::toggled, this, [=] (bool checked) {
        core::ConfigStore setting;
        extraCandidateDate2->setEnabled(checked && candidateCB->isChecked());
        AppConfig::instance().data().candidateSetting.extraCandidateDate2En = checked;
        setting.setValue(core::kCandidateSettingExtraDate2En, checked);
    });
    checked = setting.value(core::kCandidateSettingExtraDate2En, false).value<bool>();
    extraCandidateDateCB2->setChecked(checked);

    //extraCandidateDate2->setEnabled(false);
    connect(candidateCB, &QCheckBox::toggled, this, [=] (bool checked) {
        core::ConfigStore setting;
        AppConfig::instance().data().candidateSetting.isCandidate = checked;
        onlyCandidateCB->setEnabled(checked);
        prioCandidateCB->setEnabled(checked);
        forceCandidateCB->setEnabled(checked);
        noSeatCB->setEnabled(checked);
        acceptNewTrainCB->setEnabled(checked);
        sbox1->setEnabled(checked && acceptNewTrainCB->isChecked());
        sbox2->setEnabled(checked && acceptNewTrainCB->isChecked());
        extraCandidateDateCB->setEnabled(checked);
        extraCandidateDateCB2->setEnabled(checked);
        extraCandidateDate->setEnabled(checked && extraCandidateDateCB->isChecked());
        extraCandidateDate2->setEnabled(checked && extraCandidateDateCB2->isChecked());
        setting.setValue(core::kCandidateSettingCandidateTicket, checked);
    });

    bool candidateChecked = setting.value(core::kCandidateSettingCandidateTicket, false).value<bool>();
    candidateCB->setChecked(candidateChecked);
    onlyCandidateCB->setEnabled(candidateChecked);
    prioCandidateCB->setEnabled(candidateChecked);
    forceCandidateCB->setEnabled(candidateChecked);
    noSeatCB->setEnabled(candidateChecked);
    acceptNewTrainCB->setEnabled(candidateChecked);
    checked = setting.value(core::kCandidateSettingAcceptNewTrain, false).value<bool>();
    acceptNewTrainCB->setChecked(checked);

    sbox1->setEnabled(candidateChecked && checked);
    sbox2->setEnabled(candidateChecked && checked);

    extraCandidateDateCB->setEnabled(candidateChecked);
    extraCandidateDateCB2->setEnabled(candidateChecked);

    checked = setting.value(core::kCandidateSettingExtraDateEn, false).value<bool>();
    extraCandidateDate->setEnabled(candidateChecked && checked);
    checked = setting.value(core::kCandidateSettingExtraDate2En, false).value<bool>();
    extraCandidateDate2->setEnabled(candidateChecked && checked);

    QVBoxLayout *vlayout2 = new QVBoxLayout;
    vlayout2->addWidget(extraCandidateDateCB);
    vlayout2->addWidget(extraCandidateDate);
    vlayout2->addWidget(extraCandidateDateCB2);
    vlayout2->addWidget(extraCandidateDate2);
    vlayout2->addStretch();

    vlayout->addWidget(candidateCB);
    vlayout->addWidget(onlyCandidateCB);
    vlayout->addWidget(prioCandidateCB);
    vlayout->addWidget(forceCandidateCB);
    vlayout->addWidget(noSeatCB);
    vlayout->addWidget(acceptNewTrainCB);
    QHBoxLayout *hlayout2 = new QHBoxLayout;
    hlayout2->addWidget(sbox1);
    hlayout2->addWidget(label);
    hlayout2->addWidget(sbox2);
    hlayout2->addWidget(label2);
    hlayout2->addStretch();
    vlayout->addLayout(hlayout2);
    vlayout->addStretch();
    hlayout->addLayout(vlayout);
    hlayout->addLayout(vlayout2);
    hlayout->addStretch();
    groupBox->setLayout(hlayout);
    hlayout = new QHBoxLayout;
    label = new QLabel(tr("候补截止兑现时间："));
    QComboBox *candidateTimeCB = new QComboBox;
    QStringList candidateEndTimeText = {
        _("开车前20分钟"),
        _("开车前1小时"),
        _("开车前2小时"),
        _("开车前3小时"),
        _("开车前6小时"),
        _("开车前12小时"),
        _("开车前1天"),
        _("开车前2天"),
        _("开车前3天"),
        _("开车前4天"),
        _("开车前5天"),
        _("开车前6天"),
        _("开车前7天")
    };
    candidateTimeCB->addItems(candidateEndTimeText);
    connect(candidateTimeCB, &QComboBox::currentIndexChanged, this, [] (int index) {
        ConfigData *configData = &AppConfig::instance().data();
        const QList<int> &minutesList = core::candidateEndMinutes();
        Q_ASSERT(index < minutesList.size());
        configData->candidateSetting.selectedEndCandidateMinutes = minutesList[index];
        core::ConfigStore setting;
        setting.setValue(core::kCandidateSettingEndCandidateIndex, index);
    });
    int index = setting.value(core::kCandidateSettingEndCandidateIndex, 3).value<int>();
    candidateTimeCB->setCurrentIndex(index);

    hlayout->addWidget(label);
    hlayout->addWidget(candidateTimeCB);
    hlayout->addStretch();
    QVBoxLayout *outLayout = new QVBoxLayout;
    outLayout->addWidget(groupBox);
    outLayout->addLayout(hlayout);

    QWidget *widget = new QWidget;
    widget->setLayout(outLayout);
    tab->addTab(widget, tr("候补设置"));
}

void SettingDialog::log(const QString &message)
{
    if (nh) {
        nh->logBus()->post(message);
    }
}

void SettingDialog::sendMailWork(const QString &mailMsg)
{
    ConfigData *configData = &AppConfig::instance().data();
    if (!smtpEmail) {
        smtpEmail = new SimpleSmtpEmail;
        smtpEmail->setHost(configData->notifySetting.emailNotify.emailServer);
        smtpEmail->setPort(configData->notifySetting.emailNotify.emailPort);
        smtpEmail->setSsl(configData->notifySetting.emailNotify.enableSsl);
        connect(smtpEmail, &SmtpEmail::mailStateNotify, this, [this] (enum MAILSTATE state, QString error, QString errorDetail) {
            if (state == EMAILSUCCESS) {
                emailTestMsgLa->setText(_("邮件通知发送成功"));
                log(_("邮件通知发送成功"));
            } else {
                emailTestMsgLa->setText(_("邮件通知发送失败，错误详情%1").arg(error));
                if (!errorDetail.isEmpty()) {
                    log(errorDetail);
                }
            }

            //smtpEmail->disconnect();
            if (emailTestTimer) {
                emailTestTimer->stop();
                delete emailTestTimer;
                emailTestTimer = nullptr;
            }
            smtpEmail->deleteLater();
            //delete smtpEmail;
            smtpEmail = nullptr;
        });
    }
    if (!emailTestTimer) {
        emailTestTimer = new QTimer;
        emailTestTimer->setInterval(15 * 1000);
        connect(emailTestTimer, &QTimer::timeout, this, [=] () {
            emailTestMsgLa->setText(_("邮件通知发送失败，请求超时"));
            if (smtpEmail) {
                smtpEmail->disconnect();
            }
            emailTestTimer->stop();
            //delete emailTestTimer;
            emailTestTimer->deleteLater();
            emailTestTimer = nullptr;
            delete smtpEmail;
            smtpEmail = nullptr;
        });
        emailTestTimer->start();
    }
    emailTestMsgLa->clear();

    std::vector<std::string> cclist;
    std::vector<std::string> recevier;
    for (auto &rcv : configData->notifySetting.emailNotify.receiverEmailAddress) {
        recevier.push_back(rcv.toStdString());
    }
    smtpEmail->sendEmail(configData->notifySetting.emailNotify.senderEmailAddress.toStdString(),
                         configData->notifySetting.emailNotify.authCode.toStdString(),
                         recevier,
                         _("云映状态通知").toStdString(),
                         mailMsg.toStdString(),
                         cclist,
                         cclist);
}

void SettingDialog::sendMail(const QString &mailMsg)
{
    ConfigData *configData = &AppConfig::instance().data();
    if (!configData->notifySetting.emailNotify.notifyEmailEnable) {
        return;
    }
    if (configData->notifySetting.emailNotify.senderEmailAddress.isEmpty()) {
        log(_("发件人未填写，请先填写发件人"));
        return;
    }
    if (configData->notifySetting.emailNotify.authCode.isEmpty()) {
        log(_("授权码未填写，请先填写授权码"));
        return;
    }
    if (configData->notifySetting.emailNotify.receiverEmailAddress.isEmpty()) {
        log(_("收件人未填写，请先填写收件人"));
        return;
    }
    if (configData->notifySetting.emailNotify.emailServer.isEmpty()) {
        log(_("smtp域名未填写，请先填写smtp域名"));
        return;
    }
    sendMailWork(mailMsg);
}

void SettingDialog::sendTestMail()
{
    ConfigData *configData = &AppConfig::instance().data();
    if (!configData->notifySetting.emailNotify.notifyEmailEnable) {
        emailTestMsgLa->setText(_("邮件通知未启用，请先启用"));
        return;
    }
    if (configData->notifySetting.emailNotify.senderEmailAddress.isEmpty()) {
        emailTestMsgLa->setText(_("发件人未填写，请先填写发件人"));
        return;
    }
    if (configData->notifySetting.emailNotify.authCode.isEmpty()) {
        emailTestMsgLa->setText(_("授权码未填写，请先填写授权码"));
        return;
    }
    if (configData->notifySetting.emailNotify.receiverEmailAddress.isEmpty()) {
        emailTestMsgLa->setText(_("收件人未填写，请先填写收件人"));
        return;
    }
    if (configData->notifySetting.emailNotify.emailServer.isEmpty()) {
        emailTestMsgLa->setText(_("smtp域名未填写，请先填写smtp域名"));
        return;
    }
    QString mailMsg = _("这是一条来自云映的测试通知消息，如果您收到此消息，说明您已成功配置。"
                        "若您未进行过相关操作可能是别人误填了您的邮箱地址，请忽略本消息");
    sendMailWork(mailMsg);
}

void SettingDialog::notifySetting(QTabWidget *tab)
{
    core::ConfigStore setting;
    QStringList domailName = {
        _("@163.com"),
        _("@126.com"),
        _("@qq.com"),
        _("@outlook.com"),
        _("@sina.com"),
        _("@gmail.com"),
        _("@yahoo.com"),
        _("@139.com"),
        _("@189.cn"),
        _("@wo.cn"),
        _("@88.com")
    };
    emailTestTimer = nullptr;
    smtpEmail = nullptr;
    QCheckBox *notifyEmailCB = new QCheckBox(tr("启用邮件通知"));
    connect(notifyEmailCB, &QCheckBox::toggled, this, [=] (bool checked) {
        AppConfig::instance().data().notifySetting.emailNotify.notifyEmailEnable = checked;
        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifyEmailNotifyEn, checked);
    });
    bool checked = setting.value(core::kEmailNotifyEmailNotifyEn, false).value<bool>();
    notifyEmailCB->setChecked(checked);
    QVBoxLayout *vlayout = new QVBoxLayout;
    QRadioButton *easyRb = new QRadioButton(tr("简易"));
    QRadioButton *advanceRb = new QRadioButton(tr("高级"));
    QButtonGroup *bg = new QButtonGroup;
    bg->addButton(easyRb);
    bg->addButton(advanceRb);
    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->addWidget(easyRb);
    hlayout->addWidget(advanceRb);
    hlayout->addStretch();
    vlayout->addWidget(notifyEmailCB);
    vlayout->addLayout(hlayout);
    hlayout = new QHBoxLayout;
    QLineEdit *senderLe = new QLineEdit;
    QLineEdit *authCodeLe = new QLineEdit;
    QCheckBox *keepAuthCodeCB = new QCheckBox(tr("记住授权码"));
    QLineEdit *recevierLe = new QLineEdit;
    QLineEdit *domainLe = new QLineEdit;
    recevierLe->setPlaceholderText(tr("需要@xxx后缀，多个收件人以，分隔"));
    recevierLe->setToolTip(_("收件人可以填发件人自己"));
    QComboBox *domainCB = new QComboBox;
    domainCB->addItems(domailName);
    connect(domainCB, &QComboBox::currentTextChanged, this, [domainCB] (QString text) {
        ConfigData *configData = &AppConfig::instance().data();
        core::ConfigStore setting;
        QStringList emailServer = {
            _("smtp.163.com"),
            _("smtp.126.com"),
            _("smtp.qq.com"),
            _("smtp.outlook.com"),
            _("smtp.sina.com"),
            _("smtp.gmail.com"),
            _("smtp.mail.yahoo.com"),
            _("smtp.139.com"),
            _("smtp.189.cn"),
            _("smtp.wo.cn"),
            _("smtp.88.com")
        };
        QStringList addr = configData->notifySetting.emailNotify.senderEmailAddress.split('@');
        if (!addr.isEmpty()) {
            configData->notifySetting.emailNotify.senderEmailAddress = addr[0] + text;

            setting.setValue(core::kEmailNotifySenderMailDdress,
                             configData->notifySetting.emailNotify.senderEmailAddress);
        }

        if (!configData->notifySetting.emailNotify.advanceMode) {
            int index = domainCB->currentIndex();
            Q_ASSERT(index < emailServer.size());
            configData->notifySetting.emailNotify.emailServer = emailServer[index];
        }
    });
    connect(senderLe, &QLineEdit::textChanged, this, [=] (QString text) {
        ConfigData *configData = &AppConfig::instance().data();
        QString addr = text.trimmed();
        QString domain = domainCB->currentText();
        if (!configData->notifySetting.emailNotify.advanceMode) {
            configData->notifySetting.emailNotify.senderEmailAddress =
                addr + domain;
        } else {
            configData->notifySetting.emailNotify.senderEmailAddress =
                addr;
        }

        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifySenderMailDdress,
                         text);
        if (domain != _("@yahoo.com")) {
            text = _("smtp") + domain.replace('@', '.');
        } else {
            text = _("smtp.mail.yahoo.com");
        }

        if (!configData->notifySetting.emailNotify.advanceMode) {
            setting.setValue(core::kEmailNotifyEmailServer,
                             text);
            configData->notifySetting.emailNotify.emailServer = text;
            domainLe->setText(text);
        }
    });

    connect(authCodeLe, &QLineEdit::textChanged, this, [] (QString text) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.emailNotify.authCode = text.trimmed();
        if (configData->notifySetting.emailNotify.keepAuthCode && !text.isEmpty()) {
            core::ConfigStore setting;
            QString crypt = sm4_encrypt_ecb(text, SM4_KEY_SECRET);
            setting.setValue(core::kEmailNotifyAuthCode,
                             crypt);
        }
    });
    QString text = setting.value(core::kEmailNotifyAuthCode,
                                 _("")).value<QString>();
    if (!text.isEmpty()) {
        QString plain = sm4_decrypt_ecb(text, SM4_KEY_SECRET);
        authCodeLe->setText(plain);
    }
    authCodeLe->setPlaceholderText(_("授权码"));
    authCodeLe->setEchoMode(QLineEdit::Password);
    connect(recevierLe, &QLineEdit::textChanged, this, [] (QString text) {
        ConfigData *configData = &AppConfig::instance().data();
        QStringList address = text.split(',');
        configData->notifySetting.emailNotify.receiverEmailAddress.clear();
        for (auto &addr : address) {
            configData->notifySetting.emailNotify.receiverEmailAddress
                .push_back(addr.trimmed());
        }
        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifyReceiverMailAddress,
                         configData->notifySetting.emailNotify.receiverEmailAddress);
    });
    text = setting.value(core::kEmailNotifyReceiverMailAddress,
                                 _("")).value<QString>();
    recevierLe->setText(text);

    QLabel *label = new QLabel(tr("发件人"));
    hlayout->addWidget(label);
    hlayout->addWidget(senderLe);
    hlayout->addWidget(domainCB);
    vlayout->addLayout(hlayout);
    label = new QLabel(tr("授权码"));
    hlayout = new QHBoxLayout;
    hlayout->addWidget(label);
    hlayout->addWidget(authCodeLe);
    vlayout->addLayout(hlayout);
    hlayout = new QHBoxLayout;
    label = new QLabel(tr("收件人"));
    hlayout->addWidget(label);
    hlayout->addWidget(recevierLe);
    vlayout->addLayout(hlayout);

    emailTestMsgLa = new QLabel;
    emailTestMsgLa->setStyleSheet(_("color: red"));
    vlayout->addWidget(emailTestMsgLa);

    connect(domainLe, &QLineEdit::textChanged, this, [] (QString text) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.emailNotify.emailServer = text;
        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifyEmailServer,
                         text);
    });
    text = setting.value(core::kEmailNotifyEmailServer,
                         _("")).value<QString>();
    domainLe->setText(text);
    QLabel *smtpDomailLa = new QLabel(tr("smtp域名"));

    hlayout = new QHBoxLayout;
    hlayout->addWidget(smtpDomailLa);
    hlayout->addWidget(domainLe);
    vlayout->addLayout(hlayout);
    QLabel *smtpPortLa = new QLabel(tr("smtp端口"));
    hlayout = new QHBoxLayout;
    hlayout->addWidget(smtpPortLa);
    QCheckBox *useSsl = new QCheckBox(tr("ssl加密发送"));
    QSpinBox *portSb = new QSpinBox;
    connect(portSb, &QSpinBox::valueChanged, this, [] (int value) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.emailNotify.emailPort = value;
        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifyEmailPort,
                         value);
    });
    int value = setting.value(core::kEmailNotifyEmailPort,
                         465).value<int>();
    portSb->setMinimum(1);
    portSb->setMaximum(65535);
    portSb->setValue(value);
    portSb->setMinimumWidth(60);
    portSb->setAlignment(Qt::AlignRight);
    hlayout->addWidget(portSb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    smtpDomailLa->hide();
    domainLe->hide();
    smtpPortLa->hide();
    portSb->hide();
    connect(advanceRb, &QPushButton::toggled, this, [=] (bool checked) {
        if (checked) {
            domainCB->hide();
            smtpDomailLa->show();
            domainLe->show();
            smtpPortLa->show();
            portSb->show();
            senderLe->setPlaceholderText(tr("需要@xxx后缀"));
        } else {
            domainCB->show();
            smtpDomailLa->hide();
            domainLe->hide();
            smtpPortLa->hide();
            portSb->hide();
            senderLe->setPlaceholderText(tr("不需要@xxx后缀"));
            portSb->setValue(useSsl->isChecked() ? 465 : 25);
        }
        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifyAdvanceMode, checked);
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.emailNotify.advanceMode = checked;
    });
    checked = setting.value(core::kEmailNotifyAdvanceMode,
                               false).value<bool>();
    advanceRb->setChecked(checked);
    easyRb->setChecked(!checked);
    senderLe->setPlaceholderText(checked ? tr("需要@xxx后缀") : tr("不需要@xxx后缀"));

    connect(useSsl, &QCheckBox::toggled, this, [advanceRb] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.emailNotify.enableSsl = checked;
        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifyEmailEnableSsl,
                         checked);
        if (!advanceRb->isChecked()) {
            configData->notifySetting.emailNotify.emailPort = checked ? 465 : 25;
        }
    });
    checked = setting.value(core::kEmailNotifyEmailEnableSsl,
                            true).value<bool>();
    useSsl->setChecked(checked);
    vlayout->addWidget(useSsl);
    connect(keepAuthCodeCB, &QCheckBox::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.emailNotify.keepAuthCode = checked;
        core::ConfigStore setting;
        setting.setValue(core::kEmailNotifyKeepAuthCode,
                         checked);
    });
    checked = setting.value(core::kEmailNotifyKeepAuthCode,
                            true).value<bool>();
    keepAuthCodeCB->setChecked(checked);
    vlayout->addWidget(keepAuthCodeCB);

    text = setting.value(core::kEmailNotifySenderMailDdress,
                                 _("")).value<QString>();
    senderLe->setText(text);
    QHBoxLayout *hlayout1 = new QHBoxLayout;
    QPushButton *testMail = new QPushButton(tr("测试发送"));
    connect(testMail, &QPushButton::clicked, this, &SettingDialog::sendTestMail);
    testMail->setToolTip(tr("您稍后将收到主题为'云映状态通知'的邮件"));
    hlayout1->addStretch();
    hlayout1->addWidget(testMail);
    hlayout1->addStretch();
    vlayout->addLayout(hlayout1);
    vlayout->addStretch();
    hlayout = new QHBoxLayout;
    hlayout->addLayout(vlayout);
    hlayout->addStretch();

    QWidget *widget = new QWidget;
    widget->setLayout(hlayout);
    tab->addTab(widget, tr("邮件通知"));
}

void SettingDialog::sendWxNotify(const QString &msg)
{
    ConfigData *configData = &AppConfig::instance().data();
    if (configData->notifySetting.wxNotify.enable &&
        !configData->notifySetting.wxNotify.sendKey.isEmpty()) {
        const QString wxKey = configData->notifySetting.wxNotify.sendKey;
        NetHelper *net = nh;
        net->post([net, wxKey, msg]() { net->support()->sendWxNotify(wxKey, msg); });
    }
}

void SettingDialog::sendWxNotifyReply(QVariantMap &varMap)
{
    qDebug() << varMap;
    QVariantMap data = varMap[_("data")].toMap();
    int errNum = data[_("errno")].toInt();
    if (errNum != 0) {
        QString errStr = data[_("error")].toString();
        log(_("消息发送失败：") + errStr);
        wxNotifyLabel->setText(_("消息发送失败：") + errStr);
        return;
    }
    notifyPushId = data[_("pushid")].toString();
    notifyReadKey = data[_("readkey")].toString();
    if (!notifyStatusTimer) {
        notifyStatusTimer = new QTimer;
        notifyStatusTimer->setInterval(3000);
        connect(notifyStatusTimer, &QTimer::timeout, this, [this] () {
            queryWxNotifyStatus();
            notifyStatusTimer->stop();
            notifyStatusTimer->deleteLater();
            notifyStatusTimer = nullptr;
        });
        notifyStatusTimer->start();
    } else {
        if (!notifyStatusTimer->isActive()) {
            notifyStatusTimer->setInterval(3000);
            notifyStatusTimer->start();
        }
    }
}

void SettingDialog::queryWxNotifyStatus()
{
    const QString pushId = notifyPushId;
    const QString readKey = notifyReadKey;
    NetHelper *net = nh;
    net->post([net, pushId, readKey]() { net->support()->queryWxNotifyStatus(pushId, readKey); });
}

void SettingDialog::queryWxNotifyStatusReply(QVariantMap &varMap)
{
    qDebug() << varMap;
    QVariantMap data = varMap[_("data")].toMap();
    int errNum = data[_("errno")].toInt();
    if (errNum != 0) {
        QString errStr = data[_("error")].toString();
        log(_("消息发送失败：") + errStr);
        wxNotifyLabel->setText(_("消息发送失败：") + errStr);
        return;
    }
    QByteArray wxStatus = data[_("wxstatus")].toByteArray();
    if (!wxStatus.isEmpty()) {
        QJsonParseError error;
        QJsonDocument doc = QJsonDocument::fromJson(wxStatus, &error);
        if (error.error != QJsonParseError::NoError || doc.isNull()) {
            log(_("无法获取发送状态：无效数据"));
            wxNotifyLabel->setText(_("无法获取发送状态：无效数据"));
            return;
        } else {
            QVariantMap wxData = doc.toVariant().toMap();
            int errCode = wxData[_("errcode")].toInt();
            if (errCode != 0) {
                QString errMsg = wxData[_("errmsg")].toString();
                if (!errMsg.isEmpty()) {
                    log(errMsg);
                    wxNotifyLabel->setText(errMsg);
                } else {
                    log(_("无法获取发送状态：未知错误"));
                    wxNotifyLabel->setText(_("无法获取发送状态：未知错误"));
                }
            } else {
                log(_("微信通知消息发送成功"));
                wxNotifyLabel->setText(_("微信通知消息发送成功"));
            }
        }
    }
}

void SettingDialog::wxNotifySetting(QTabWidget *tab)
{
    QCheckBox *enableCB = new QCheckBox(tr("启用"));
    QLabel *msgla = new QLabel;

    msgla->setText(tr("调用server酱消息接口，可发企业微信应用、手机\n"
                      "客户端、群机器人、微信服务号消息，请点击下方链\n"
                      "接扫码关注获得SendKey，并将SendKey填入下方的\n"
                      "输入框中。如失效请重新获取SendKey"));
    QLabel *linkla = new QLabel;
    linkla->setText(_("<a href=\"https://sct.ftqq.com/login\">点我</a>"));
    linkla->setOpenExternalLinks(true);
    QCheckBox *keepSendKeyCb = new QCheckBox(tr("记住SendKey"));
    QLineEdit *sendKeyLe = new QLineEdit;
    connect(sendKeyLe, &QLineEdit::textChanged, this, [sendKeyLe] () {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.wxNotify.sendKey = sendKeyLe->text().trimmed();
        if (configData->notifySetting.wxNotify.keepSendKey) {
            core::ConfigStore setting;
            setting.setValue(core::kWxNotifySendKey,
                             configData->notifySetting.wxNotify.sendKey);
        }
    });
    sendKeyLe->setPlaceholderText(tr("这里粘贴SendKey"));
    QLabel *la = new QLabel(tr("SendKey"));
    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->addWidget(la);
    hlayout->addWidget(sendKeyLe);
    hlayout->addStretch();

    connect(keepSendKeyCb, &QCheckBox::toggled, this, [] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.wxNotify.keepSendKey = checked;
        core::ConfigStore setting;
        setting.setValue(core::kWxNotifyKeepSendKey, checked);
    });
    QHBoxLayout *outhlayout = new QHBoxLayout;
    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->addWidget(enableCB);
    vlayout->addWidget(msgla);
    vlayout->addWidget(linkla);
    vlayout->addLayout(hlayout);

    hlayout = new QHBoxLayout;
    hlayout->addWidget(keepSendKeyCb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    wxNotifyLabel = new QLabel;
    wxNotifyLabel->setStyleSheet(_("color: red"));
    notifyStatusTimer = nullptr;
    QPushButton *testPb = new QPushButton(tr("测试"));
    connect(testPb, &QPushButton::clicked, this, [this] () {
        QString msg = _("云映测试消息，收到此消息说明通知配置成功");
        sendWxNotify(msg);
        wxNotifyLabel->clear();
    });
    connect(enableCB, &QCheckBox::toggled, this, [=] (bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->notifySetting.wxNotify.enable = checked;
        core::ConfigStore setting;
        setting.setValue(core::kWxNotifyEnable, checked);
        sendKeyLe->setEnabled(checked);
        keepSendKeyCb->setEnabled(checked);
        testPb->setEnabled(checked);
    });
    core::ConfigStore setting;
    bool checked = setting.value(core::kWxNotifyKeepSendKey, true).value<bool>();
    keepSendKeyCb->setChecked(checked);
    if (checked) {
        QString text = setting.value(core::kWxNotifySendKey, _("")).value<QString>();
        sendKeyLe->setText(text);
    }
    checked = setting.value(core::kWxNotifyEnable, false).value<bool>();
    enableCB->setChecked(checked);
    keepSendKeyCb->setEnabled(checked);
    sendKeyLe->setEnabled(checked);
    testPb->setEnabled(checked);

    vlayout->addWidget(wxNotifyLabel);

    hlayout = new QHBoxLayout;
    hlayout->addStretch();
    hlayout->addWidget(testPb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    vlayout->addStretch();
    outhlayout->addLayout(vlayout);
    outhlayout->addStretch();

    QWidget *widget = new QWidget;
    widget->setLayout(outhlayout);
    tab->addTab(widget, tr("微信通知"));
}

void SettingDialog::paySetting(QTabWidget *tab)
{
    QVBoxLayout *vlayout = new QVBoxLayout;
    MultiAreaLabel *mlabel = new MultiAreaLabel(this, 12);
    QCheckBox *activePayCB = new QCheckBox(_("主动唤起支付（非自动支付，仅打开支付页面，仍需手动支付）"));
    connect(activePayCB, &QCheckBox::toggled, this, [mlabel](bool checked) {
        ConfigData *configData = &AppConfig::instance().data();
        configData->paySetting.activePay = checked;
        core::ConfigStore setting;
        setting.setValue(core::kPaySettingActivePay, checked);
        if (checked) {
            mlabel->show();
        } else {
            mlabel->hide();
        }
    });

    QStringList bankFiles = {
                             ":/icon/images/bank_zfb.png",
                             ":/icon/images/bank_wx.png",
                             ":/icon/images/bank_zgyl.png",
                             ":/icon/images/bank_gsyh.png",
                            ":/icon/images/bank_nyyh.png",
                            ":/icon/images/bank_zgyh.png",
                            ":/icon/images/bank_jsyh.png",
                            ":/icon/images/bank_zsyh.png",
                            ":/icon/images/bank_ycyh.png",
                            ":/icon/images/bank_jtyh.png",
                            ":/icon/images/bank_ztytk.png",
                            ":/icon/images/bank_wk.png"
    };
    mlabel->setAreasPixmap(bankFiles);
    connect(mlabel, &MultiAreaLabel::clicked, this, [mlabel]() {
        int areaSel = mlabel->areaSelected();
        if (areaSel < EPAYMETHODMAX) {
            core::ConfigStore setting;
            setting.setValue(core::kPaySettingPayMethod, areaSel);
        }
        ConfigData *configData = &AppConfig::instance().data();
        if (areaSel < EPAYMETHODMAX) {
            configData->paySetting.payMethod = (enum PayMethodE)areaSel;
        }
    });
    core::ConfigStore setting;
    bool checked = setting.value(core::kPaySettingActivePay, false).value<bool>();
    activePayCB->setChecked(checked);
    if (!checked) {
        mlabel->hide();
    }
    int payMethod = setting.value(core::kPaySettingPayMethod, 0).value<int>();
    mlabel->setAreaSelected(payMethod);
    ConfigData *configData = &AppConfig::instance().data();
    if (payMethod < EPAYMETHODMAX) {
        configData->paySetting.payMethod = (enum PayMethodE)payMethod;
    }

    vlayout->addWidget(activePayCB);
    vlayout->addLayout(mlabel->layout());
    vlayout->addStretch();
    QWidget *widget = new QWidget;
    widget->setLayout(vlayout);
    tab->addTab(widget, tr("支付设置"));
}

void SettingDialog::setUp()
{
    QTabWidget *tabWidget = new QTabWidget;
    QVBoxLayout *vLayout = new QVBoxLayout;

    commonSetting(tabWidget);
    grabTicketSetting(tabWidget);
    candidateSetting(tabWidget);
    paySetting(tabWidget);
    notifySetting(tabWidget);
    wxNotifySetting(tabWidget);

    vLayout->addWidget(tabWidget);
    setLayout(vLayout);
    //settingDialog->resize(800, 600);
    //dialog->exec();
}

bool SettingDialog::isShortMode()
{
    return shortRb->isChecked();
}

bool SettingDialog::isRandomMode()
{
    return randomRb->isChecked();
}

bool SettingDialog::isFixedTimeMode()
{
    return fixTimeRb->isChecked();
}

bool SettingDialog::isCustomMode()
{
    return customRb->isChecked();
}

bool SettingDialog::setQueryTicketMode(enum GRABTICKETMODEE mode)
{
    if (customRb->isChecked()) {
        return false;
    }
    switch (mode) {
    case ESHORTINTERVAL:
        shortRb->setChecked(true);
        break;
    case ERANDOM:
        randomRb->setChecked(true);
        break;
    case EFIXEDTIME:
        fixTimeRb->setChecked(true);
        break;
    case ECUSTOM:
        customRb->setChecked(true);
        break;
    default:
        break;
    }
    return true;
}

// 邮件/微信通知与候补结束这几类与设置页相关的网络事件由设置页自己订阅。
void SettingDialog::wireNetEvents()
{
    connect(nh->events(), &NetEvents::mailRequested, this, &SettingDialog::sendMail, Qt::QueuedConnection);
    connect(nh->events(), &NetEvents::wxNotifyRequested, this, &SettingDialog::sendWxNotify, Qt::QueuedConnection);
    connect(nh->events(), &NetEvents::candidateDialogCloseRequested, this,
            &SettingDialog::closeCandidate, Qt::QueuedConnection);

    SupportClient *support = nh->support();
    connect(support, &SupportClient::wxNotifyReplyReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        sendWxNotifyReply(copy);
    }, Qt::QueuedConnection);
    connect(support, &SupportClient::wxNotifyStatusReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        queryWxNotifyStatusReply(copy);
    }, Qt::QueuedConnection);
}
