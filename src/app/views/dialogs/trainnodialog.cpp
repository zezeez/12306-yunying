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
    m_list = new DoubleListWidget;
    // 对话框只是模型的视图：模型一变就按快照重绘，不再靠列表计数信号
    // 去猜"选择是不是变了"。
    if (m_selection) {
        connect(m_selection, &SelectionModel::selectionChanged,
                this, &TrainNoDialog::renderFromSnapshot);
    }
}

TrainNoDialog::~TrainNoDialog()
{
}

void TrainNoDialog::setUp()
{
    // 初始化阶段只回填控件，不把控件初值写回磁盘。
    core::ConfigStore::ConfigWriteGuard writeGuard;

    QFont font;

    m_list->setMinimumWidth(300);
    m_list->setLeftTitle(tr("未选中车次："));
    m_list->setRightTitle(tr("已选中车次："));
    connect(m_list, &DoubleListWidget::listCountChanged, this, &TrainNoDialog::updateSelectedTips);

    QVBoxLayout *outvLayout = new QVBoxLayout;
    outvLayout->addWidget(m_list);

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
    renderFromSnapshot();
}

void TrainNoDialog::updateSelectedTips(int leftCount, int rightCount)
{
    QString tips = tr("已选%1/%2").arg(rightCount).arg(leftCount + rightCount);

    emit selectedTipsChanged(tips);
    syncSelection();
}

bool TrainNoDialog::hasTrain(const core::TrainIdentifyKey &trainKey) const
{
    return m_selection != nullptr && m_selection->knownTrains().contains(trainKey);
}

void TrainNoDialog::addTrain(const core::TrainChoice &choice)
{
    // 对话框不再自己维护 trainSet / trainNoMap：写入唯一来源，由模型通知重绘。
    if (m_selection) {
        m_selection->addKnownTrain(choice);
    }
}

void TrainNoDialog::addTrainFinish()
{
    m_list->setLeftCurrentRow(0);
}

void TrainNoDialog::addSelectedTrain(const core::TrainIdentifyKey &trainKey)
{
    if (m_selection && !trainKey.isEmpty()) {
        m_selection->selectTrains({trainKey});
    }
}

void TrainNoDialog::removeSelectedTrain(const core::TrainIdentifyKey &trainKey)
{
    if (m_selection && !trainKey.isEmpty()) {
        m_selection->unselectTrains({trainKey});
    }
}

void TrainNoDialog::addSelectedTrainAll()
{
    if (m_selection) {
        m_selection->selectAllKnownTrains();
    }
}

void TrainNoDialog::clearSelectedTrain()
{
    if (m_selection) {
        m_selection->clearSelectedTrains();
    }
}

void TrainNoDialog::renderFromSnapshot()
{
    if (!m_selection || m_rendering) {
        return;
    }
    m_rendering = true;
    const SelectionSnapshot snap = m_selection->snapshot();
    m_list->clearList();
    for (auto it = snap.knownTrains.constBegin(); it != snap.knownTrains.constEnd(); ++it) {
        if (snap.trainSet.contains(it.key())) {
            continue;
        }
        QListWidgetItem *item = new QListWidgetItem(it.value());
        item->setData(DoubleListWidget::KeyRole, QVariant::fromValue(it.key()));
        m_list->addLeftItem(item);
    }
    for (const core::TrainIdentifyKey &key : snap.trains) {
        QListWidgetItem *item = new QListWidgetItem(snap.knownTrains.value(key));
        item->setData(DoubleListWidget::KeyRole, QVariant::fromValue(key));
        m_list->addRightItem(item);
    }
    m_rendering = false;
    updateSelectedTips(static_cast<int>(m_list->leftListCount()),
                       static_cast<int>(m_list->rightListCount()));
}

void TrainNoDialog::syncSelection()
{
    if (!m_selection || m_rendering) {
        return;
    }
    // 用户在控件里移动条目：把右侧顺序写回模型（只有模型能决定"已选什么"）。
    QList<core::TrainIdentifyKey> list;
    QSet<core::TrainIdentifyKey> set;
    const QList<core::TrainIdentifyKey> keys = m_list->rightListKeys();
    for (const core::TrainIdentifyKey &key : keys) {
        list.append(key);
        set.insert(key);
    }
    m_selection->setTrains(list, set);
}

void TrainNoDialog::enterGrabTicketMode()
{
    m_list->setDisableEdit();
}

void TrainNoDialog::exitGrabTicketMode()
{
    m_list->setEnableEdit();
}
