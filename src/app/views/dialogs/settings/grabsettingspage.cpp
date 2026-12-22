#include "app/views/dialogs/settings/grabsettingspage.h"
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
#include <QButtonGroup>
#include <QDateTime>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QTimeEdit>
#include "core/domain/grab_setting.h"
#include <QGroupBox>
#include <QComboBox>
#include <QSpinBox>
#include <QGridLayout>


namespace app {

GrabSettingsPage::GrabSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                    app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void GrabSettingsPage::build(QTabWidget *tab)
{
    QWidget *widget = new QWidget;
    //QHBoxLayout *hLayout = new QHBoxLayout;
    //QVBoxLayout *vLayout = new QVBoxLayout;
    core::ConfigService &setting = m_settings;
    QStringList dates;
    const ConfigData *configData = m_config;
    //QGridLayout *gLayout = new QGridLayout;
    QCheckBox *grabTicketCB = new QCheckBox(tr("定时抢票"));
    QComboBox *cbox = new QComboBox;
    QDate curDate = QDate::currentDate();
    for (int i = 0; i < 5; i++) {
        dates.append(curDate.addDays(i).toString(_("MM-dd")));
    }
    cbox->addItems(dates);
    QString text = setting.value(core::kGrabSettingGrabTicketDate, 0).value<QString>();
    connect(cbox, &QComboBox::currentTextChanged, this,
            [this](const QString& text)
            {
                core::ConfigService& setting = m_settings;
                setting.setValue(core::kGrabSettingGrabTicketDate, text);
            });
    cbox->setCurrentText(text);
    QTimeEdit *timeEdit = new QTimeEdit;
    connect(grabTicketCB, &QCheckBox::toggled, this, [=] (bool checked) {
        timeEdit->setEnabled(checked);
        cbox->setEnabled(checked);
        // 这个键只表示"按时刻触发"，与下面的"刷票模式"无关。
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabFixedTime, checked);
    });
    connect(timeEdit, &QTimeEdit::timeChanged, this, [=] (QTime time) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabTicketTime, time.toString(_("hh:mm:ss")));
    });
    QString timeStr = setting.value(core::kGrabSettingGrabTicketTime, QString()).value<QString>();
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
    sbox->setKeyboardTracking(false); // #6：逐键提交会写配置并触发刷新
    sbox->setMinimum(30);
    sbox->setMaximum(3600);
    connect(sbox, &QSpinBox::valueChanged, this, [this] (int value) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingFrozenSeconds, value);
    });
    int secs = setting.value(core::kGrabSettingFrozenSeconds, 120).value<int>();
    sbox->setValue(secs);
    sbox->setEnabled(checked);
    connect(cb, &QCheckBox::toggled, this, [this, sbox] (bool checked) {
        core::ConfigService &setting = m_settings;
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
    connect(cb, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingQueryMidStation, checked);
    });
    checked = setting.value(core::kGrabSettingQueryMidStation, false).value<bool>();
    cb->setChecked(checked);
    vlayout1->addWidget(cb);

    cb = new QCheckBox(tr("学生票"));
    cb->setToolTip(tr("如果乘车人是学生，则购买学生票"));
    connect(cb, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingIsStudent, checked);
    });
    checked = setting.value(core::kGrabSettingIsStudent, false).value<bool>();
    cb->setChecked(checked);
    vlayout1->addWidget(cb);
    hlayout1->addLayout(vlayout1);
    vlayout->addLayout(hlayout1);
    vlayout->addStretch();

    QButtonGroup *btnGroup = new QButtonGroup(this);
    QGroupBox *gbox = new QGroupBox(tr("刷票模式"));
    vlayout1 = new QVBoxLayout;
    shortRb = new QRadioButton(tr("默认模式(3秒)"));
    connect(shortRb, &QRadioButton::toggled, this, [this] (bool checked) {
        if (!checked) {
            return;
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabMode, int(ESHORTINTERVAL));
    });
    vlayout1->addWidget(shortRb);
    btnGroup->addButton(shortRb);

    randomRb = new QRadioButton(tr("随机模式(2-6之间随机)"));
    connect(randomRb, &QRadioButton::toggled, this, [this] (bool checked) {
        if (!checked) {
            return;
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabMode, int(ERANDOM));
    });
    vlayout1->addWidget(randomRb);
    btnGroup->addButton(randomRb);

    fastIntervalRb = new QRadioButton(tr("高频模式(间隔1秒，连续15次后本轮按默认间隔)"));
    connect(fastIntervalRb, &QRadioButton::toggled, this, [this] (bool checked) {
        if (!checked) {
            return;
        }
        // 模式与"定时抢票（按时刻触发）"是两个键：这里只写 grab_mode。
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabMode, int(EFASTINTERVAL));
    });
    vlayout1->addWidget(fastIntervalRb);
    btnGroup->addButton(fastIntervalRb);

    sbox = new QSpinBox;
    sbox->setKeyboardTracking(false);
    customRb = new QRadioButton(tr("自定义(秒)"));
    connect(customRb, &QRadioButton::toggled, this, [this, sbox] (bool checked) {
        if (!checked) {
            return;
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabMode, int(ECUSTOM));
        sbox->setEnabled(checked);
    });
    //vlayout1->addWidget(rb);
    btnGroup->addButton(customRb);

    sbox->setMinimum(1);
    sbox->setMaximum(3600);
    connect(sbox, &QSpinBox::valueChanged, this, [this] (int value) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabSeconds, value);
    });

    secs = setting.value(core::kGrabSettingGrabSeconds, 3).value<int>();
    sbox->setValue(secs);
    // 初始选中项只反映模型，不触发上面的写盘回调。
    {
        QSignalBlocker shortBlocker(shortRb);
        QSignalBlocker randomBlocker(randomRb);
        QSignalBlocker fixTimeBlocker(fastIntervalRb);
        QSignalBlocker customBlocker(customRb);
        switch (configData->grabSetting.grabMode) {
        case ERANDOM:
            randomRb->setChecked(true);
            break;
        case EFASTINTERVAL:
            fastIntervalRb->setChecked(true);
            break;
        case ECUSTOM:
            customRb->setChecked(true);
            break;
        case ESHORTINTERVAL:
        default:
            shortRb->setChecked(true);
            break;
        }
        sbox->setEnabled(configData->grabSetting.grabMode == ECUSTOM);
    }
    hlayout1 = new QHBoxLayout;
    hlayout1->addWidget(customRb);
    hlayout1->addWidget(sbox);
    hlayout1->addStretch();
    vlayout1->addLayout(hlayout1);
    QCheckBox *acceptNewTrainCB = new QCheckBox(tr("接受增开列车"));

    QSpinBox *sbox1 = new QSpinBox;
    sbox1->setKeyboardTracking(false); // #6：逐键提交会写配置并触发刷新
    sbox1->setMinimum(0);
    sbox1->setMaximum(23);
    label = new QLabel(tr("点 - "));
    QSpinBox *sbox2 = new QSpinBox;
    sbox2->setKeyboardTracking(false);
    sbox2->setMinimum(1);
    sbox2->setMaximum(24);
    QLabel *label2 = new QLabel(tr("点"));
    connect(sbox1, &QSpinBox::valueChanged, this, [this, sbox2] (int value) {
        core::ConfigService &setting = m_settings;
        if (value >= sbox2->value()) {
            sbox2->setValue(value + 1);
            setting.setValue(core::kGrabSettingNewTrainEndHour, value + 1);
        }
        setting.setValue(core::kGrabSettingNewTrainStartHour, value);
    });
    int hour = setting.value(core::kGrabSettingNewTrainStartHour, 0).value<int>();
    sbox1->setValue(hour);
    connect(sbox2, &QSpinBox::valueChanged, this, [this, sbox1] (int value) {
        core::ConfigService &setting = m_settings;
        if (value <= sbox1->value()) {
            sbox1->setValue(value - 1);
            setting.setValue(core::kGrabSettingNewTrainStartHour, value - 1);
        }
        setting.setValue(core::kGrabSettingNewTrainEndHour, value);
    });
    hour = setting.value(core::kGrabSettingNewTrainEndHour, 24).value<int>();
    sbox2->setValue(hour);

    connect(acceptNewTrainCB, &QCheckBox::toggled, this, [=] (bool checked) {
        // 抢票流程读的是 grabSetting.acceptNewTrain，候选流程读 candidateSetting，
        // 两个开关分别持久化到各自的键。
        sbox1->setEnabled(checked);
        sbox2->setEnabled(checked);
        core::ConfigService &setting = m_settings;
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

} // namespace app
