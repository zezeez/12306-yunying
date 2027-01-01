#include "app/views/dialogs/settings/grabsettingspage.h"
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
#include <QButtonGroup>
#include <QDateTime>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QTimeEdit>
#include "core/domain/grab_setting.h"
#include "core/domain/grab_fixed_time.h"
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
    core::ConfigService &setting = m_settings;
    const ConfigData *configData = m_config;
    // 构建期由各控件的 QSignalBlocker 抑制无谓回写，但规范化后的日期/时间
    // 必须真正写回配置（AppConfig 下会同步模型与延迟落盘），不能挂在写保护里。
    const QDate curDate = QDate::currentDate();
    const QString dateFmt = QString::fromLatin1(core::kGrabTicketDateStorageFormat);
    const QString timeFmt = QStringLiteral("HH:mm:ss");

    QCheckBox *grabTicketCB = new QCheckBox(tr("定时抢票"));
    m_fixedTimeCb = grabTicketCB;
    QComboBox *cbox = new QComboBox;
    m_fixedTimeDateCb = cbox;
    cbox->setObjectName(QStringLiteral("grabTicketDateCombo"));
    cbox->setToolTip(tr("定时抢票的起抢日期（yyyy-MM-dd）"));
    for (int i = 0; i < 5; ++i) {
        const QString iso = curDate.addDays(i).toString(dateFmt);
        cbox->addItem(iso, iso);
    }
    QTimeEdit *timeEdit = new QTimeEdit;
    m_fixedTimeEdit = timeEdit;
    timeEdit->setObjectName(QStringLiteral("grabTicketTimeEdit"));
    timeEdit->setDisplayFormat(timeFmt);

    // 一次性规范化日期与时间：哨兵 "0"、旧 MM-dd、过期的今天时刻都不残留到配置里。
    const QString storedDate = core::normalizeGrabTicketDate(
        setting.value(core::kGrabSettingGrabTicketDate, QString()).toString(), curDate);
    const QString storedTime = setting.value(core::kGrabSettingGrabTicketTime, QString()).toString();
    QTime setTime = QTime::fromString(storedTime, timeFmt);
    if (!setTime.isValid()) {
        setTime = QTime::fromString(storedTime, QStringLiteral("hh:mm:ss"));
    }
    const QTime curTime = QTime::currentTime();
    if (!setTime.isValid()) {
        setTime = curTime.addSecs(3600);
    }
    QString effectiveDate = storedDate;
    if (effectiveDate == curDate.toString(dateFmt) && setTime <= curTime) {
        effectiveDate = curDate.addDays(1).toString(dateFmt);
    }
    if (cbox->findData(effectiveDate) < 0) {
        cbox->addItem(effectiveDate, effectiveDate);
    }
    cbox->setCurrentIndex(cbox->findData(effectiveDate));
    timeEdit->setTime(setTime);
    setting.setValue(core::kGrabSettingGrabTicketDate, effectiveDate);
    setting.setValue(core::kGrabSettingGrabTicketTime, setTime.toString(timeFmt));

    connect(cbox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, cbox](int index) {
                if (index < 0) {
                    return;
                }
                m_settings.setValue(core::kGrabSettingGrabTicketDate,
                                    cbox->itemData(index).toString());
            });
    connect(timeEdit, &QTimeEdit::timeChanged, this, [this](const QTime &time) {
        m_settings.setValue(core::kGrabSettingGrabTicketTime,
                            time.toString(QStringLiteral("HH:mm:ss")));
    });
    connect(grabTicketCB, &QCheckBox::toggled, this, [this](bool checked) {
        // 这个键只表示"按时刻触发"，与下面的"刷票模式"无关。
        m_settings.setValue(core::kGrabSettingGrabFixedTime, checked);
    });
    grabTicketCB->setChecked(setting.value(core::kGrabSettingGrabFixedTime, false).value<bool>());

    QVBoxLayout *vlayout = new QVBoxLayout;
    QVBoxLayout *vlayout1 = new QVBoxLayout;
    QHBoxLayout *hlayout = new QHBoxLayout;
    QHBoxLayout *hlayout1 = new QHBoxLayout;
    hlayout->addWidget(grabTicketCB);
    hlayout->addWidget(cbox);
    hlayout->addWidget(timeEdit);
    hlayout->addStretch();
    vlayout1->addLayout(hlayout);
    // 排队/抢票中的定时设置锁定提示。
    m_fixedTimeLockHint = new QLabel;
    m_fixedTimeLockHint->setObjectName(QStringLiteral("grabLockHint"));
    m_fixedTimeLockHint->setWordWrap(true);
    m_fixedTimeLockHint->hide();
    vlayout1->addWidget(m_fixedTimeLockHint);

    QCheckBox *autoFrozenCb = new QCheckBox(tr("自动冻结"));
    autoFrozenCb->setToolTip(tr("为防止频繁的无效提交，遇到订单提交失败时（缓存或其它原因）\n"
                                "冻结该车次在指定的时间内不再提交，谨慎关闭这项功能"));
    QSpinBox *frozenSb = new QSpinBox;
    frozenSb->setKeyboardTracking(false); // 逐键提交会写配置并触发刷新
    frozenSb->setMinimum(30);
    frozenSb->setMaximum(3600);
    frozenSb->setValue(setting.value(core::kGrabSettingFrozenSeconds, 120).value<int>());
    connect(frozenSb, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int value) {
        m_settings.setValue(core::kGrabSettingFrozenSeconds, value);
    });
    connect(autoFrozenCb, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setValue(core::kGrabSettingAutoFrozenTrain, checked);
    });
    autoFrozenCb->setChecked(setting.value(core::kGrabSettingAutoFrozenTrain, true).value<bool>());
    QLabel *frozenLabel = new QLabel(tr("秒"));
    hlayout = new QHBoxLayout;
    hlayout->addWidget(autoFrozenCb);
    hlayout->addWidget(frozenSb);
    hlayout->addWidget(frozenLabel);
    hlayout->addStretch();
    vlayout1->addLayout(hlayout);

    QCheckBox *cb = new QCheckBox(tr("无票时自动查询沿途车站"));
    cb->setToolTip(tr("中间车站有票时则提示"));
    connect(cb, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setValue(core::kGrabSettingQueryMidStation, checked);
    });
    cb->setChecked(setting.value(core::kGrabSettingQueryMidStation, false).value<bool>());
    vlayout1->addWidget(cb);

    QCheckBox *fastSubmitCb = new QCheckBox(tr("快速提交"));
    fastSubmitCb->setObjectName(QStringLiteral("grabFastSubmitCb"));
    fastSubmitCb->setToolTip(tr("开新一轮下单时跳过登录状态校验（checkUser），"
                                "直接提交订单（submitOrderRequest）；\n"
                                "后续流程跳过实时余票/排队查询（getQueueCount），"
                                "订单校验完成后直接确认。\n"
                                "省两次网络往返，但少了登录态预检与余票提示，"
                                "登录态失效时会在提交阶段才发现。默认不勾选。"));
    connect(fastSubmitCb, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setValue(core::kGrabSettingFastSubmit, checked);
    });
    fastSubmitCb->setChecked(setting.value(core::kGrabSettingFastSubmit, false).value<bool>());
    vlayout1->addWidget(fastSubmitCb);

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

    QSpinBox *sbox = new QSpinBox;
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
    // vlayout1->addWidget(rb);
    btnGroup->addButton(customRb);

    sbox->setMinimum(1);
    sbox->setMaximum(3600);
    connect(sbox, &QSpinBox::valueChanged, this, [this] (int value) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kGrabSettingGrabSeconds, value);
    });

    const int grabSecs = setting.value(core::kGrabSettingGrabSeconds, 3).value<int>();
    sbox->setValue(grabSecs);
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
    // 抢票增开列车属于“车次/范围”而非“刷票模式”，移出刷票分组并标明作用域。
    QCheckBox *acceptNewTrainCB = new QCheckBox(tr("接受增开列车（抢票）"));
    acceptNewTrainCB->setObjectName(QStringLiteral("grabAcceptNewTrainCb"));
    acceptNewTrainCB->setToolTip(tr("仅在抢票流程中接受增开列车（grab_setting/accept_new_train）。\n"
                                    "与“候补设置”里的“接受增开列车（候补）”互不共用开关；"
                                    "勾选后在右侧时段内接受增开车。"));

    QSpinBox *sbox1 = new QSpinBox;
    sbox1->setKeyboardTracking(false); // 逐键提交会写配置并触发刷新
    sbox1->setMinimum(0);
    sbox1->setMaximum(23);
    QLabel *label = new QLabel(tr("点 - "));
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

    connect(acceptNewTrainCB, &QCheckBox::toggled, this, [this](bool checked) {
        // 抢票流程读的是 grabSetting.acceptNewTrain，候选流程读 candidateSetting，
        // 两个开关分别持久化到各自的键。
        m_settings.setValue(core::kGrabSettingAcceptNewTrain, checked);
    });
    acceptNewTrainCB->setChecked(
        setting.value(core::kGrabSettingAcceptNewTrain, false).value<bool>());

    // 所有子控件的启用态只由这一个函数决定，避免初值取自错误的布尔变量。
    const auto refreshEnabled = [=]() {
        const bool fixedTime = grabTicketCB->isChecked();
        cbox->setEnabled(fixedTime);
        timeEdit->setEnabled(fixedTime);
        const bool frozen = autoFrozenCb->isChecked();
        frozenSb->setEnabled(frozen);
        frozenLabel->setEnabled(frozen);
        const bool acceptNewTrain = acceptNewTrainCB->isChecked();
        sbox1->setEnabled(acceptNewTrain);
        sbox2->setEnabled(acceptNewTrain);
        sbox->setEnabled(customRb->isChecked());
    };
    refreshEnabled();
    // 所有影响子控件启用态的开关都汇入同一个刷新函数，避免初值与运行期分叉。
    connect(grabTicketCB, &QCheckBox::toggled, this,
            [refreshEnabled](bool) { refreshEnabled(); });
    connect(autoFrozenCb, &QCheckBox::toggled, this,
            [refreshEnabled](bool) { refreshEnabled(); });
    connect(acceptNewTrainCB, &QCheckBox::toggled, this,
            [refreshEnabled](bool) { refreshEnabled(); });
    connect(customRb, &QRadioButton::toggled, this,
            [refreshEnabled](bool) { refreshEnabled(); });

    hlayout1 = new QHBoxLayout;
    hlayout1->addWidget(acceptNewTrainCB);
    hlayout1->addWidget(sbox1);
    hlayout1->addWidget(label);
    hlayout1->addWidget(sbox2);
    hlayout1->addWidget(label2);
    hlayout1->addStretch();
    sbox1->setToolTip(tr("接受增开列车的起始小时（0-23 点）"));
    sbox2->setToolTip(tr("接受增开列车的截止小时（1-24 点，默认 0-24 全天）"));

    // 归到独立的“抢票范围”分组，不再混进刷票模式分组。
    QGroupBox *scopeBox = new QGroupBox(tr("抢票范围"));
    scopeBox->setObjectName(QStringLiteral("grabScopeGroup"));
    QVBoxLayout *scopeLayout = new QVBoxLayout;
    scopeLayout->addLayout(hlayout1);
    scopeBox->setLayout(scopeLayout);

    gbox->setLayout(vlayout1);
    vlayout->addWidget(gbox);
    vlayout->addWidget(scopeBox);

    // 定时抢票优化：仅作用于定时排队的首轮查询，按平均时延 RTT 提前启动；
    // 与刷票模式（grab_mode）完全独立，不改写用户的轮询节奏。
    QGroupBox *optimizeBox = new QGroupBox(tr("定时抢票优化"));
    optimizeBox->setObjectName(QStringLiteral("grabFixedTimeOptimizeGroup"));
    m_fixedTimeOptimizeGroup = optimizeBox;
    optimizeBox->setToolTip(
        tr("仅作用于「定时抢票」的首轮查询：按平均时延 RTT 的 1/2 或 1/4 在设定开售时刻前提前启动查询，\n"
           "让请求在开售时刻附近到达 12306；若首轮回包显示尚未开售（无可预订车次），立即补查一次。\n"
           "平均时延取自「平均时延统计」（尚无 30 分钟采样时取最近请求均值）。"));
    QButtonGroup *optimizeGroup = new QButtonGroup(this);
    optimizeGroup->setObjectName(QStringLiteral("grabFixedTimeOptimizeButtonGroup"));
    QRadioButton *optimizeNoneRb = new QRadioButton(tr("默认（不提前）"));
    optimizeNoneRb->setToolTip(tr("定时抢票到点才发首轮查询，不使用 RTT 提前量。"));
    QRadioButton *optimizeHalfRttRb = new QRadioButton(tr("首次查询提前1/2 RTT"));
    optimizeHalfRttRb->setToolTip(
        tr("按平均时延 RTT 的 1/2 提前启动首轮查询（例如 RTT 200ms 则提前 100ms），\n"
           "让请求在开售时刻附近到达；若查到尚未开售，立即补查一次。"));
    QRadioButton *optimizeQuarterRttRb = new QRadioButton(tr("首次查询提前1/4 RTT"));
    optimizeQuarterRttRb->setToolTip(
        tr("按平均时延 RTT 的 1/4 提前启动首轮查询（例如 RTT 200ms 则提前 50ms），\n"
           "比 1/2 RTT 更保守；若查到尚未开售，立即补查一次。"));
    const auto writeFixedTimeOptimize = [this](GRABTIMEOPTIMIZEE mode) {
        m_settings.setValue(core::kGrabSettingFixedTimeOptimize, int(mode));
    };
    connect(optimizeNoneRb, &QRadioButton::toggled, this,
            [writeFixedTimeOptimize](bool checked) {
                if (checked) {
                    writeFixedTimeOptimize(EGRABTIMEOPTIMIZENONE);
                }
            });
    connect(optimizeHalfRttRb, &QRadioButton::toggled, this,
            [writeFixedTimeOptimize](bool checked) {
                if (checked) {
                    writeFixedTimeOptimize(EGRABTIMEOPTIMIZEHALFRTT);
                }
            });
    connect(optimizeQuarterRttRb, &QRadioButton::toggled, this,
            [writeFixedTimeOptimize](bool checked) {
                if (checked) {
                    writeFixedTimeOptimize(EGRABTIMEOPTIMIZEQUARTERRTT);
                }
            });
    optimizeGroup->addButton(optimizeNoneRb);
    optimizeGroup->addButton(optimizeHalfRttRb);
    optimizeGroup->addButton(optimizeQuarterRttRb);
    // 初值只反映模型，不触发上面的写盘回调（与刷票模式那一组同做法）。
    {
        QSignalBlocker noneBlocker(optimizeNoneRb);
        QSignalBlocker halfBlocker(optimizeHalfRttRb);
        QSignalBlocker quarterBlocker(optimizeQuarterRttRb);
        switch (configData->grabSetting.fixedTimeOptimize) {
        case EGRABTIMEOPTIMIZEHALFRTT:
            optimizeHalfRttRb->setChecked(true);
            break;
        case EGRABTIMEOPTIMIZEQUARTERRTT:
            optimizeQuarterRttRb->setChecked(true);
            break;
        case EGRABTIMEOPTIMIZENONE:
        default:
            optimizeNoneRb->setChecked(true);
            break;
        }
    }
    QVBoxLayout *optimizeLayout = new QVBoxLayout;
    optimizeLayout->addWidget(optimizeNoneRb);
    optimizeLayout->addWidget(optimizeHalfRttRb);
    optimizeLayout->addWidget(optimizeQuarterRttRb);
    optimizeBox->setLayout(optimizeLayout);
    vlayout->addWidget(optimizeBox);

    // 静音车厢席位偏好：三组互斥单选按钮。
    // 官网确认订单页的静音车厢板块（jy_divnew）就是两个同 name="quitecar" 的
    // 复选框，value 分别是 J（优先分配）与 F（不分配），都不勾则提交 "0"。
    // 官网用 onchange 手动把同组其余复选框取消勾选，这里用 QButtonGroup
    // 直接给出互斥，把那三种状态原样搬过来。
    QGroupBox *silentCarBox = new QGroupBox(tr("静音车厢席位偏好"));
    silentCarBox->setObjectName(QStringLiteral("silentCarModeGroupBox"));
    // 父对象给 this：按钮组与页面同生命周期，不会成为进程级常驻对象。
    QButtonGroup *silentCarGroup = new QButtonGroup(this);
    silentCarGroup->setObjectName(QStringLiteral("silentCarModeGroup"));
    QRadioButton *silentCarDefaultRb = new QRadioButton(tr("默认"));
    silentCarDefaultRb->setToolTip(
        tr("不表态：席位由系统自动分配（官网提交 is_jy=0）。\n"
           "与官网“两个都不选”时一致。"));
    QRadioButton *silentCarPreferRb = new QRadioButton(tr("分配静音车厢"));
    silentCarPreferRb->setToolTip(
        tr("请优先为我分配“静音车厢”席位（官网提交 is_jy=J）。\n"
           "这是“优先”不是“强制”：分不到静音车厢也会照常出票。"));
    QRadioButton *silentCarAvoidRb = new QRadioButton(tr("不分配静音车厢"));
    silentCarAvoidRb->setToolTip(
        tr("请不要为我分配“静音车厢”席位（官网提交 is_jy=F）。\n"
           "若余票紧张、二等座仅剩静音车厢，购票将无法成功；"
           "如需提升购票成功率，建议改回“默认”。"));

    const auto writeSilentCarMode = [this](SILENTCARMODEE mode) {
        m_settings.setValue(core::kGrabSettingSilentCarMode, int(mode));
    };
    connect(silentCarDefaultRb, &QRadioButton::toggled, this, [writeSilentCarMode](bool checked) {
        if (checked) {
            writeSilentCarMode(ESILENTCARNONE);
        }
    });
    connect(silentCarPreferRb, &QRadioButton::toggled, this, [writeSilentCarMode](bool checked) {
        if (checked) {
            writeSilentCarMode(ESILENTCARPREFER);
        }
    });
    connect(silentCarAvoidRb, &QRadioButton::toggled, this, [writeSilentCarMode](bool checked) {
        if (checked) {
            writeSilentCarMode(ESILENTCARAVOID);
        }
    });
    silentCarGroup->addButton(silentCarDefaultRb);
    silentCarGroup->addButton(silentCarPreferRb);
    silentCarGroup->addButton(silentCarAvoidRb);

    // 初值只反映模型，不触发上面的写盘回调（与刷票模式那一组同做法）。
    {
        QSignalBlocker defaultBlocker(silentCarDefaultRb);
        QSignalBlocker preferBlocker(silentCarPreferRb);
        QSignalBlocker avoidBlocker(silentCarAvoidRb);
        switch (configData->grabSetting.silentCarMode) {
        case ESILENTCARPREFER:
            silentCarPreferRb->setChecked(true);
            break;
        case ESILENTCARAVOID:
            silentCarAvoidRb->setChecked(true);
            break;
        case ESILENTCARNONE:
        default:
            silentCarDefaultRb->setChecked(true);
            break;
        }
    }

    QVBoxLayout *silentCarLayout = new QVBoxLayout;
    silentCarLayout->addWidget(silentCarDefaultRb);
    silentCarLayout->addWidget(silentCarPreferRb);
    silentCarLayout->addWidget(silentCarAvoidRb);
    // 不分配静音车厢可能导致购票失败的警示常驻可见，不只藏在 tooltip。
    QLabel *silentCarHint = new QLabel;
    silentCarHint->setObjectName(QStringLiteral("settingsHint"));
    silentCarHint->setWordWrap(true);
    const auto refreshSilentCarHint = [silentCarHint, silentCarAvoidRb]() {
        if (silentCarAvoidRb->isChecked()) {
            silentCarHint->setText(tr("风险提示：余票紧张、二等座仅剩静音车厢时购票将无法成功；"
                                      "如需提升成功率建议改回“默认”"));
            silentCarHint->setProperty("warning", true);
        } else {
            silentCarHint->setText(tr("默认由系统分配；选择“分配静音车厢”为优先而非强制"));
            silentCarHint->setProperty("warning", false);
        }
        app::theme::repolish(silentCarHint);
    };
    connect(silentCarAvoidRb, &QRadioButton::toggled, this,
            [refreshSilentCarHint](bool) { refreshSilentCarHint(); });
    refreshSilentCarHint();
    silentCarLayout->addWidget(silentCarHint);
    silentCarBox->setLayout(silentCarLayout);
    vlayout->addWidget(silentCarBox);

    widget->setLayout(vlayout);
    tab->addTab(widget, tr("抢票设置"));
}

void GrabSettingsPage::setFixedTimeLocked(bool pending, bool grabbing)
{
    const bool locked = pending;
    for (QWidget *w : {static_cast<QWidget *>(m_fixedTimeCb),
                       static_cast<QWidget *>(m_fixedTimeDateCb),
                       static_cast<QWidget *>(m_fixedTimeEdit),
                       static_cast<QWidget *>(m_fixedTimeOptimizeGroup)}) {
        if (w != nullptr) {
            w->setEnabled(!locked);
        }
    }
    if (m_fixedTimeLockHint == nullptr) {
        return;
    }
    if (pending) {
        m_fixedTimeLockHint->setText(tr("定时抢票已排队，如需改期请先取消排队"));
        m_fixedTimeLockHint->show();
    } else if (grabbing) {
        m_fixedTimeLockHint->setText(tr("定时抢票设置将在下一次开始抢票时生效"));
        m_fixedTimeLockHint->show();
    } else {
        m_fixedTimeLockHint->hide();
    }
}

} // namespace app
