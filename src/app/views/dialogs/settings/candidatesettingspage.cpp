#include "app/views/dialogs/settings/candidatesettingspage.h"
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
#include <QDateEdit>
#include <QDateTime>
#include <QSpinBox>
#include "core/config/candidate_end_minutes.h"
#include <QGroupBox>


namespace app {

CandidateSettingsPage::CandidateSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                             app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void CandidateSettingsPage::build(QTabWidget *tab)
{
    core::ConfigService &setting = m_settings;
    QGroupBox *groupBox = new QGroupBox;
    QVBoxLayout *vlayout = new QVBoxLayout;
    QHBoxLayout *hlayout = new QHBoxLayout;

    candidateCB = new QCheckBox(tr("候补购票"));
    connect(candidateCB, &QCheckBox::toggled, this, [this] (bool checked) {
        m_settings.setValue(core::kCandidateSettingCandidateTicket, checked);
        if (m_refreshEnabled) {
            m_refreshEnabled();
        }
        emit optionalSettingChanged();
    });

    // 这三个细项会改变清单里「启用 · 只候补/优先候补/强制候补」的摘要，
    // 写完配置必须通知清单重读，否则设置页变了、清单仍显示旧模式。
    QCheckBox *onlyCandidateCB = new QCheckBox(tr("只候补不购票"));
    connect(onlyCandidateCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCandidateSettingOnlyCandidate, checked);
        emit optionalSettingChanged();
    });
    bool checked = setting.value(core::kCandidateSettingOnlyCandidate, false).value<bool>();
    onlyCandidateCB->setChecked(checked);
    QCheckBox *prioCandidateCB = new QCheckBox(tr("优先候补"));
    connect(prioCandidateCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCandidateSettingPrioCandidate, checked);
        emit optionalSettingChanged();
    });
    checked = setting.value(core::kCandidateSettingPrioCandidate, false).value<bool>();
    prioCandidateCB->setChecked(checked);
    QCheckBox *forceCandidateCB = new QCheckBox(tr("强制候补"));
    connect(forceCandidateCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCandidateSettingForceCandidate, checked);
        emit optionalSettingChanged();
    });
    checked = setting.value(core::kCandidateSettingForceCandidate, false).value<bool>();
    forceCandidateCB->setChecked(checked);
    forceCandidateCB->setToolTip(tr("即使有票也强制提交候补，可能导致订单失败，谨慎使用"));
    QCheckBox *noSeatCB = new QCheckBox(tr("接受无座"));
    connect(noSeatCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCandidateSettingAcceptNoSeat, checked);
    });
    checked = setting.value(core::kCandidateSettingAcceptNoSeat, false).value<bool>();
    noSeatCB->setChecked(checked);
    // M28：与抢票页同名不同键的开关做明确区分，并说明作用域。
    QCheckBox *acceptNewTrainCB = new QCheckBox(tr("接受增开列车（候补）"));
    acceptNewTrainCB->setObjectName(QStringLiteral("candidateAcceptNewTrainCb"));
    acceptNewTrainCB->setToolTip(tr("仅在提交候补订单时接受增开列车（candidate_setting/accept_new_train）。\n"
                                    "与“抢票设置”里的“接受增开列车（抢票）”互不共用开关；"
                                    "下方时段仅在勾选本项后生效。"));

    QSpinBox *sbox1 = new QSpinBox;
    sbox1->setKeyboardTracking(false); // #6：逐键提交会写配置并触发刷新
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
            setting.setValue(core::kCandidateSettingExtraEndHour, value + 1);
        }
        setting.setValue(core::kCandidateSettingExtraStartHour, value);
    });

    connect(sbox2, &QSpinBox::valueChanged, this, [this, sbox1] (int value) {
        core::ConfigService &setting = m_settings;
        if (value <= sbox1->value()) {
            sbox1->setValue(value - 1);
            setting.setValue(core::kCandidateSettingExtraStartHour, value - 1);
        }
        setting.setValue(core::kCandidateSettingExtraEndHour, value);
    });
    // M28：先回填起始小时再回填截止小时，且回填期屏蔽信号——
    // 原先先 setValue(end=24) 后 setValue(start=8) 会触发 valueChanged 互纠回调把 end 改写成 9。
    {
        const QSignalBlocker blockStart(sbox1);
        const QSignalBlocker blockEnd(sbox2);
        int hour = setting.value(core::kCandidateSettingExtraStartHour, 0).value<int>();
        sbox1->setValue(hour);
        hour = setting.value(core::kCandidateSettingExtraEndHour, 24).value<int>();
        sbox2->setValue(hour);
    }

    connect(acceptNewTrainCB, &QCheckBox::toggled, this, [=] (bool checked) {
        sbox1->setEnabled(checked && candidateEnabled());
        sbox2->setEnabled(checked && candidateEnabled());
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCandidateSettingAcceptNewTrain, checked);
    });

    QCheckBox *extraCandidateDateCB = new QCheckBox(tr("额外的候补日期："));
    QDateEdit *extraCandidateDate = new QDateEdit;
    QDate curDate = QDate::currentDate();
    QDate setDate;
    extraCandidateDate->setDisplayFormat(_("yyyy-MM-dd"));
    extraCandidateDate->setDateRange(curDate, curDate.addDays(14));
    connect(extraCandidateDate, &QDateEdit::dateChanged, this, [this] (QDate date) {
        core::ConfigService &setting = m_settings;
        QString s = date.toString(_("yyyy-MM-dd"));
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
        core::ConfigService &setting = m_settings;
        extraCandidateDate->setEnabled(checked && candidateEnabled());
        setting.setValue(core::kCandidateSettingExtraDateEn, checked);
    });
    checked = setting.value(core::kCandidateSettingExtraDateEn, false).value<bool>();
    extraCandidateDateCB->setChecked(checked);
    //extraCandidateDate->setEnabled(false);
    QCheckBox *extraCandidateDateCB2 = new QCheckBox(tr("额外的候补日期："));
    QDateEdit *extraCandidateDate2 = new QDateEdit;
    extraCandidateDate2->setDisplayFormat(_("yyyy-MM-dd"));
    extraCandidateDate2->setDateRange(curDate, curDate.addDays(14));
    connect(extraCandidateDate2, &QDateEdit::dateChanged, this, [this] (QDate date) {
        core::ConfigService &setting = m_settings;
        QString s = date.toString(_("yyyy-MM-dd"));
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
        core::ConfigService &setting = m_settings;
        extraCandidateDate2->setEnabled(checked && candidateEnabled());
        setting.setValue(core::kCandidateSettingExtraDate2En, checked);
    });
    checked = setting.value(core::kCandidateSettingExtraDate2En, false).value<bool>();
    extraCandidateDateCB2->setChecked(checked);

    //extraCandidateDate2->setEnabled(false);
    // 本页的「候补购票」勾选框决定细项是否可编辑。
    m_refreshEnabled = [=]() {
        const bool enabled = candidateEnabled();
        onlyCandidateCB->setEnabled(enabled);
        prioCandidateCB->setEnabled(enabled);
        forceCandidateCB->setEnabled(enabled);
        noSeatCB->setEnabled(enabled);
        acceptNewTrainCB->setEnabled(enabled);
        sbox1->setEnabled(enabled && acceptNewTrainCB->isChecked());
        sbox2->setEnabled(enabled && acceptNewTrainCB->isChecked());
        extraCandidateDateCB->setEnabled(enabled);
        extraCandidateDateCB2->setEnabled(enabled);
        extraCandidateDate->setEnabled(enabled && extraCandidateDateCB->isChecked());
        extraCandidateDate2->setEnabled(enabled && extraCandidateDateCB2->isChecked());
    };

    candidateCB->setChecked(setting.value(core::kCandidateSettingCandidateTicket, false).value<bool>());
    checked = setting.value(core::kCandidateSettingAcceptNewTrain, false).value<bool>();
    acceptNewTrainCB->setChecked(checked);
    m_refreshEnabled();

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
    connect(candidateTimeCB, &QComboBox::currentIndexChanged, this, [this] (int index) {
        // selectedEndCandidateMinutes 由 EndCandidateIndex 的绑定 setter 同步到模型。
        const QList<int> &minutesList = core::candidateEndMinutes();
        if (index < 0 || index >= minutesList.size()) {
            return;
        }
        core::ConfigService &setting = m_settings;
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

bool CandidateSettingsPage::candidateEnabled() const
{
    return m_settings.value(core::kCandidateSettingCandidateTicket, false).toBool();
}

} // namespace app
