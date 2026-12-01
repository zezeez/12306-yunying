#include "app/ui/dialog/trainnodialog.h"
#include "core/data/config_keys.h"
#include "core/data/config_store.h"
#include "core/domain/train_description.h"
#include "core/domain/literals.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "app/ui/selectionmodel.h"
#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QStandardItemModel>
#include <QRadioButton>
#include <QButtonGroup>
#include <QGroupBox>
#include <QTimeEdit>
TrainNoDialog::TrainNoDialog(SelectionModel *selection, ConfigData *config, QWidget *parent) :
    QDialog(parent)
{
    m_selection = selection;
    m_config = config;
    dListWidget = new DoubleListWidget;
}

TrainNoDialog::~TrainNoDialog()
{
}

void TrainNoDialog::setUp()
{
    QFont font;

    dListWidget->setMinimumWidth(300);
    dListWidget->setLeftTitle(tr("未选中车次："));
    dListWidget->setRightTitle(tr("已选中车次："));
    connect(dListWidget, &DoubleListWidget::listCountChanged, this, &TrainNoDialog::updateSelectedTips);

    QVBoxLayout *outvLayout = new QVBoxLayout;
    outvLayout->addWidget(dListWidget);

    font.setPointSize(10);
    QVBoxLayout *vLayout4 = new QVBoxLayout;
    QButtonGroup *btnGroup = new QButtonGroup;
    QRadioButton *rb = new QRadioButton(tr("按选中车次的顺序提交"));
    rb->setFont(font);
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.strictTrainPrio = checked;
        core::ConfigStore setting;
        setting.setValue(core::kTrainStrictTrain, checked);
    });
    core::ConfigStore setting;
    bool checked = setting.value(core::kTrainStrictTrain, false).value<bool>();
    rb->setChecked(checked);
    rb->setFont(font);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    rb = new QRadioButton(tr("按列车发车时间顺序提交"));
    rb->setFont(font);
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.strictStartTimePrio = checked;
        core::ConfigStore setting;
        setting.setValue(core::kTrainStrictStartTime, checked);
    });
    checked = setting.value(core::kTrainStrictStartTime, false).value<bool>();
    rb->setChecked(checked);
    rb->setFont(font);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    rb = new QRadioButton(tr("行程时间短的车次优先提交"));
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.travelTimeShortPrio = checked;
        core::ConfigStore setting;
        setting.setValue(core::kTrainTravelTimeShort, checked);
    });
    checked = setting.value(core::kTrainTravelTimeShort, false).value<bool>();
    rb->setChecked(checked);
    rb->setFont(font);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);

    QRadioButton *suffientRb = new QRadioButton(tr("余票充足的车次优先提交"));
    QRadioButton *defaultRb = new QRadioButton(tr("默认"));
    QRadioButton *preferGRb = new QRadioButton(tr("G开头的优先提交"));
    QRadioButton *preferDRb = new QRadioButton(tr("D开头的优先提交"));
    QRadioButton *timeRangeRb = new QRadioButton(tr("以下时间段优先提交"));
    QButtonGroup *btnGroup2 = new QButtonGroup;

    connect(suffientRb, &QRadioButton::toggled, this, [=](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.sufficientTicketPrio = checked;
        defaultRb->setEnabled(checked);
        preferGRb->setEnabled(checked);
        preferDRb->setEnabled(checked);
        timeRangeRb->setEnabled(checked);
        core::ConfigStore setting;
        setting.setValue(core::kTrainSufficientTicket, checked);
    });
    checked = setting.value(core::kTrainSufficientTicket, true).value<bool>();
    suffientRb->setChecked(checked);
    suffientRb->setFont(font);
    defaultRb->setEnabled(checked);
    preferGRb->setEnabled(checked);
    preferDRb->setEnabled(checked);
    timeRangeRb->setEnabled(checked);

    btnGroup->addButton(suffientRb);
    vLayout4->addWidget(suffientRb);
    //rb->setChecked(true);

    QVBoxLayout *vLayout5 = new QVBoxLayout;

    // “默认优先”没有自己的存储：它等价于“既不优先 G 也不优先 D”。
    connect(defaultRb, &QRadioButton::toggled, this, [this](bool checked) {
        if (!checked) {
            return;
        }
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.preferGPrio = false;
        configData->grabSetting.trainPrio.preferDPrio = false;
        core::ConfigStore setting;
        setting.setValue(core::kTrainPreferG, false);
        setting.setValue(core::kTrainPreferD, false);
    });
    checked = !(*m_config).grabSetting.trainPrio.preferGPrio &&
              !(*m_config).grabSetting.trainPrio.preferDPrio;
    defaultRb->setChecked(checked);
    defaultRb->setFont(font);
    btnGroup2->addButton(defaultRb);
    vLayout5->addWidget(defaultRb);

    connect(preferGRb, &QRadioButton::toggled, this, [this](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.preferGPrio = checked;
        core::ConfigStore setting;
        setting.setValue(core::kTrainPreferG, checked);
    });

    checked = setting.value(core::kTrainPreferG, false).value<bool>();
    preferGRb->setChecked(checked);
    preferGRb->setFont(font);

    btnGroup2->addButton(preferGRb);
    vLayout5->addWidget(preferGRb);

    connect(preferDRb, &QRadioButton::toggled, this, [this](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.preferDPrio = checked;
        core::ConfigStore setting;
        setting.setValue(core::kTrainPreferD, checked);
    });
    checked = setting.value(core::kTrainPreferD, false).value<bool>();
    preferDRb->setChecked(checked);
    preferDRb->setFont(font);
    btnGroup2->addButton(preferDRb);
    vLayout5->addWidget(preferDRb);

    connect(timeRangeRb, &QRadioButton::toggled, this, [this](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.preferTimeRangePrio = checked;
        core::ConfigStore setting;
        setting.setValue(core::kTrainPreferTimeRange, checked);
    });
    checked = setting.value(core::kTrainPreferTimeRange, false).value<bool>();
    timeRangeRb->setChecked(checked);
    timeRangeRb->setFont(font);
    btnGroup2->addButton(timeRangeRb);
    vLayout5->addWidget(timeRangeRb);

    vLayout4->setSpacing(1);
    vLayout5->setContentsMargins(2, 2, 2, 2);
    vLayout4->addStretch();
    outvLayout->addLayout(vLayout4);

    QHBoxLayout *hLayout2 = new QHBoxLayout;
    QTimeEdit *timeEdit1 = new QTimeEdit;
    QTimeEdit *timeEdit2 = new QTimeEdit;
    connect(timeEdit1, &QDateTimeEdit::timeChanged, this, [=] (QTime time) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.timeRange.beginHour = time.hour();
        configData->grabSetting.trainPrio.timeRange.beginMinute = time.minute();
        core::ConfigStore setting;
        if (time >= timeEdit2->time()) {
            timeEdit2->setTime(QTime(time.hour() + 1, timeEdit2->time().minute(),
                                     timeEdit2->time().second()));
            setting.setValue(core::kTrainEndHour, time.hour() + 1);
            setting.setValue(core::kTrainEndMinute, timeEdit2->time().minute());
        }
        setting.setValue(core::kTrainBeginHour, time.hour());
        setting.setValue(core::kTrainBeginMinute, time.minute());
    });

    connect(timeEdit2, &QDateTimeEdit::timeChanged, this, [=] (QTime time) {
        ConfigData *configData = m_config;
        configData->grabSetting.trainPrio.timeRange.endHour = time.hour();
        configData->grabSetting.trainPrio.timeRange.endMinute = time.minute();
        core::ConfigStore setting;

        if (time <= timeEdit1->time()) {
            timeEdit1->setTime(QTime(time.hour() - 1, timeEdit1->time().minute(),
                                     timeEdit1->time().second()));
            setting.setValue(core::kTrainBeginHour, time.hour() - 1);
            setting.setValue(core::kTrainBeginMinute, timeEdit1->time().minute());
        }
        setting.setValue(core::kTrainEndHour, time.hour());
        setting.setValue(core::kTrainEndMinute, time.minute());
    });
    timeEdit1->setDisplayFormat(QStringLiteral("hh:mm"));
    timeEdit1->setTime(QTime(8, 0));
    timeEdit1->setMaximumTime(QTime(22, 59, 0));
    timeEdit2->setDisplayFormat(QStringLiteral("hh:mm"));
    timeEdit2->setTime(QTime(12, 0));
    timeEdit2->setMaximumTime(QTime(23, 59, 0));
    timeEdit2->setMinimumTime(QTime(1, 0, 0));
    int hour = setting.value(core::kTrainBeginHour, 8).value<int>();
    int minute = setting.value(core::kTrainBeginMinute, 0).value<int>();
    timeEdit1->setTime(QTime(hour, minute));
    hour = setting.value(core::kTrainEndHour, 12).value<int>();
    minute = setting.value(core::kTrainEndMinute, 0).value<int>();
    timeEdit2->setTime(QTime(hour, minute));

    hLayout2->addWidget(timeEdit1);
    QLabel *label = new QLabel(QStringLiteral("-"));
    hLayout2->addWidget(label);
    hLayout2->addWidget(timeEdit2);
    hLayout2->addStretch();
    hLayout2->setContentsMargins(30, 2, 2, 2);
    QGroupBox *groupBox = new QGroupBox;
    groupBox->setLayout(vLayout5);
    groupBox->setFlat(true);
    vLayout5->setSpacing(1);
    vLayout5->setContentsMargins(2, 2, 2, 2);
    vLayout5->addStretch();

    outvLayout->addWidget(groupBox);
    outvLayout->addLayout(hLayout2);
    outvLayout->addStretch();

    QPushButton *pb = new QPushButton(tr("确定"));
    connect(pb, &QPushButton::clicked, this, &TrainNoDialog::hide);
    QHBoxLayout *hLayout1 = new QHBoxLayout;
    hLayout1->addStretch();
    hLayout1->addWidget(pb);
    hLayout1->addStretch();

    outvLayout->addLayout(hLayout1);

    setLayout(outvLayout);
    setWindowTitle(tr("选择车次"));
    syncSelection();
}

void TrainNoDialog::updateSelectedTips(int leftCount, int rightCount)
{
    QString tips = tr("已选%1/%2").arg(rightCount).arg(leftCount + rightCount);

    emit selectedTipsChanged(tips);
    syncSelection();
}

bool TrainNoDialog::hasTrain(const QString &trainInfo)
{
    return trainSet.contains(trainInfo);
}

void TrainNoDialog::addTrain(const QString &trainInfo, const QString &trainNo)
{
    if (!hasTrain(trainInfo)) {
        dListWidget->addLeftItem(trainInfo, Qt::MatchStartsWith);
        trainSet.insert(trainInfo);
        trainNoMap.insert(trainInfo.split(' ')[0], trainNo);
    }
}

void TrainNoDialog::addTrainFinish()
{
    dListWidget->setLeftCurrentRow(0);
}

void TrainNoDialog::addSelectedTrain(const QString &trainInfo)
{
    if (!trainInfo.isEmpty()) {
        // 列表项放的是 trainLabelWithTime（带时刻、末尾括号），而这里收到的是 trainLabel
        // （不带时刻、括号紧跟站名）。先按原样匹配一次，落空再用去括号前缀匹配，
        // 否则点"预订"不会报错也不会移动任何一条。
        if (!dListWidget->moveLeftItemToRight(trainInfo + ' ', Qt::MatchStartsWith)) {
            dListWidget->moveLeftItemToRight(core::trainLabelMatchPrefix(trainInfo), Qt::MatchStartsWith);
        }
    }
}

void TrainNoDialog::removeSelectedTrain(const QString &trainInfo)
{
    if (!trainInfo.isEmpty()) {
        if (!dListWidget->moveRightItemToLeft(trainInfo + ' ', Qt::MatchStartsWith)) {
            dListWidget->moveRightItemToLeft(core::trainLabelMatchPrefix(trainInfo), Qt::MatchStartsWith);
        }
    }
}

void TrainNoDialog::addSelectedTrainAll()
{
    dListWidget->moveCurrentLeftItemToRightAll();
}

void TrainNoDialog::clearSelectedTrain()
{
    dListWidget->moveCurrentRightItemToLeftAll();
}

void TrainNoDialog::clearUnSelectedTrain()
{
    dListWidget->clearLeftList();
    trainSet.clear();
    trainNoMap.clear();
}

void TrainNoDialog::syncSelection()
{
    if (!m_selection) {
        return;
    }
    // 列表项是带时刻的完整描述，选择模型只存前三个字段（车次、始发、终到）。
    QList<QString> list;
    QSet<QString> set;
    for (const QString &item : dListWidget->rightListContent()) {
        const QStringList part = item.split(' ');
        if (part.size() < 3) {
            continue;
        }
        const QString label = part[0] + ' ' + part[1] + ' ' + part[2];
        list.append(label);
        set.insert(label);
    }
    m_selection->setTrains(list, set);
}

const QSet<QString> &TrainNoDialog::getAllTrainSet() const
{
    return trainSet;
}

const QMap<QString, QString> &TrainNoDialog::getTrainNoMap() const
{
    return trainNoMap;
}

void TrainNoDialog::enterGrabTicketMode()
{
    dListWidget->setDisableEdit();
}

void TrainNoDialog::exitGrabTicketMode()
{
    dListWidget->setEnableEdit();
}
