#include "app/views/dialogs/trainnodialog.h"
#include "core/config/config_keys.h"
#include "core/config/config_store.h"
#include "core/domain/train_description.h"
#include "core/domain/literals.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "app/state/selectionmodel.h"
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
    // 初始化阶段只回填控件，不把控件初值写回磁盘。
    core::ConfigStore::ConfigWriteGuard writeGuard;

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
    QRadioButton *preferXGRb = new QRadioButton(tr("X/G优先提交"));
    QRadioButton *preferTKRb = new QRadioButton(tr("T/K优先提交"));
    QRadioButton *timeRangeRb = new QRadioButton(tr("以下时间段优先提交"));
    QButtonGroup *btnGroup2 = new QButtonGroup;

    connect(suffientRb, &QRadioButton::toggled, this, [=](bool checked) {
        defaultRb->setEnabled(checked);
        preferXGRb->setEnabled(checked);
        preferTKRb->setEnabled(checked);
        timeRangeRb->setEnabled(checked);
        core::ConfigStore setting;
        setting.setValue(core::kTrainSufficientTicket, checked);
    });
    checked = setting.value(core::kTrainSufficientTicket, true).value<bool>();
    suffientRb->setChecked(checked);
    suffientRb->setFont(font);
    defaultRb->setEnabled(checked);
    preferXGRb->setEnabled(checked);
    preferTKRb->setEnabled(checked);
    timeRangeRb->setEnabled(checked);

    btnGroup->addButton(suffientRb);
    vLayout4->addWidget(suffientRb);
    //rb->setChecked(true);

    QVBoxLayout *vLayout5 = new QVBoxLayout;

    // “默认优先”没有自己的存储：它等价于“既不优先 X/G 也不优先 T/K”。
    connect(defaultRb, &QRadioButton::toggled, this, [this](bool checked) {
        if (!checked) {
            return;
        }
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

    connect(preferXGRb, &QRadioButton::toggled, this, [this](bool checked) {
        core::ConfigStore setting;
        setting.setValue(core::kTrainPreferG, checked);
    });

    checked = setting.value(core::kTrainPreferG, false).value<bool>();
    preferXGRb->setChecked(checked);
    preferXGRb->setFont(font);

    btnGroup2->addButton(preferXGRb);
    vLayout5->addWidget(preferXGRb);

    connect(preferTKRb, &QRadioButton::toggled, this, [this](bool checked) {
        core::ConfigStore setting;
        setting.setValue(core::kTrainPreferD, checked);
    });
    checked = setting.value(core::kTrainPreferD, false).value<bool>();
    preferTKRb->setChecked(checked);
    preferTKRb->setFont(font);
    btnGroup2->addButton(preferTKRb);
    vLayout5->addWidget(preferTKRb);

    connect(timeRangeRb, &QRadioButton::toggled, this, [this](bool checked) {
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

bool TrainNoDialog::hasTrain(const core::TrainIdentifyKey &trainKey) const
{
    return trainSet.contains(trainKey);
}

void TrainNoDialog::addTrain(const core::TrainChoice &choice)
{
    // 车次身份（core::TrainIdentifyKey）是这趟车的身份：算法、冻结表与这里
    // 用的是同一组字段，不再是各自拼出来的串。
    const core::TrainIdentifyKey key = choice.label();
    if (key.isEmpty() || trainSet.contains(key)) {
        return;
    }
    trainSet.insert(key);
    trainNoMap.insert(choice.code, choice.trainNo);

    // 同一趟车已经在"已选中"列表里（清空未选中列表后 trainSet 被清过）：
    // 不要再往左列塞一条，同一个键在两侧各有一条界面就重了。
    if (dListWidget->rightListKeys().contains(key)) {
        return;
    }

    QListWidgetItem *item = new QListWidgetItem(choice.displayLabel());
    item->setData(DoubleListWidget::KeyRole, QVariant::fromValue(key));
    dListWidget->addLeftItem(item);
}

void TrainNoDialog::addTrainFinish()
{
    dListWidget->setLeftCurrentRow(0);
}

void TrainNoDialog::addSelectedTrain(const core::TrainIdentifyKey &trainKey)
{
    if (!trainKey.isEmpty()) {
        dListWidget->moveLeftItemToRightByKey(trainKey);
    }
}

void TrainNoDialog::removeSelectedTrain(const core::TrainIdentifyKey &trainKey)
{
    if (!trainKey.isEmpty()) {
        dListWidget->moveRightItemToLeftByKey(trainKey);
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
    // 选中集合直接取列表项携带的车次身份（core::TrainIdentifyKey）。
    // 以前是把展示文本按空格切开再拼键，右括号被吃掉，拼出来的串与算法用的
    // 键永远不相等，用户勾选的车次对算法完全不可见。
    QList<core::TrainIdentifyKey> list;
    QSet<core::TrainIdentifyKey> set;
    const QList<core::TrainIdentifyKey> keys = dListWidget->rightListKeys();
    for (const core::TrainIdentifyKey &key : keys) {
        list.append(key);
        set.insert(key);
    }
    m_selection->setTrains(list, set);
}

const QSet<core::TrainIdentifyKey> &TrainNoDialog::getAllTrainSet() const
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
