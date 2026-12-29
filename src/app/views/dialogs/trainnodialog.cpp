#include "app/views/dialogs/trainnodialog.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/domain/train_description.h"
#include "core/domain/time_window.h"
#include "core/domain/literals.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "app/state/selectionmodel.h"
#include "app/services/theme.h"
#include <QWidget>
#include <QColor>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QStandardItemModel>
#include <QRadioButton>
#include <QButtonGroup>
#include <QGroupBox>
#include <QLabel>
#include <QTimeEdit>
#include <QTimer>
#include <QSignalBlocker>
#include <QScopedValueRollback>

namespace {
// 车次身份的键语义由模板提供；DoubleListWidget 本身不认识 TrainIdentifyKey。
using TrainKeys = DoubleListKeyAdapter<core::TrainIdentifyKey>;
} // namespace

TrainNoDialog::TrainNoDialog(SelectionModel *selection, const ConfigData *config,
                             core::ConfigService &configService, QWidget *parent) :
    QDialog(parent)
    , m_configService(configService)
{
    m_selection = selection;
    m_config = config;
    m_list = new DoubleListWidget;
    TrainKeys::install(m_list);
    // 对话框只是模型的视图：模型一变就按快照重绘，不再靠列表计数信号
    // 去猜"选择是不是变了"。
    if (m_selection) {
        connect(m_selection, &SelectionModel::selectionChanged,
                this, &TrainNoDialog::renderFromSnapshot);
    }
    // 用户搬动/重排条目 → 把列表结果写回模型。两条连接是对话框的逻辑接线，
    // 不依赖 setUp() 是否已经把布局搭好，因此放在构造里。
    connect(m_list, &DoubleListWidget::listCountChanged,
            this, &TrainNoDialog::updateSelectedTips);
    // 上移/下移只改顺序、不改数量：listCountChanged 不会发，靠这条写回模型。
    connect(m_list, &DoubleListWidget::listOrderChanged,
            this, &TrainNoDialog::syncSelection);
}

TrainNoDialog::~TrainNoDialog()
{
}

void TrainNoDialog::setUp()
{
    // 初始化阶段只回填控件，不把控件初值写回磁盘。
    core::ConfigService::ConfigWriteGuard writeGuard;

    QFont font;

    m_list->setMinimumWidth(300);
    m_list->setLeftTitle(tr("未选中车次："));
    m_list->setRightTitle(tr("已选中车次："));

    QVBoxLayout *outvLayout = new QVBoxLayout;
    outvLayout->addWidget(m_list);

    font.setPointSize(10);
    QVBoxLayout *vLayout4 = new QVBoxLayout;
    QButtonGroup *btnGroup = new QButtonGroup(this);
    QRadioButton *rb = new QRadioButton(tr("按选中车次的顺序提交"));
    rb->setFont(font);
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kTrainStrictTrain, checked);
    });
    core::ConfigService &setting = m_configService;
    bool checked = setting.value(core::kTrainStrictTrain, false).value<bool>();
    rb->setChecked(checked);
    rb->setFont(font);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    rb = new QRadioButton(tr("按列车发车时间顺序提交"));
    rb->setFont(font);
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kTrainStrictStartTime, checked);
    });
    checked = setting.value(core::kTrainStrictStartTime, false).value<bool>();
    rb->setChecked(checked);
    rb->setFont(font);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    rb = new QRadioButton(tr("行程时间短的车次优先提交"));
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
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
    m_timeRangeRb = new QRadioButton(tr("以下时间段优先提交"));
    QRadioButton *timeRangeRb = m_timeRangeRb;
    QButtonGroup *btnGroup2 = new QButtonGroup(this);
    // H8：只有"余票充足"且选中"以下时间段优先提交"时，两个时间编辑框才可编辑；
    // 其余规则下修改会被忽略，必须禁用并给出可见说明，避免用户误以为生效。
    const auto refreshTimeEditsEnabled = [this, timeRangeRb, suffientRb]() {
        const bool enabled = suffientRb->isChecked() && timeRangeRb->isChecked();
        if (m_timeEdit1 != nullptr) {
            m_timeEdit1->setEnabled(enabled);
        }
        if (m_timeEdit2 != nullptr) {
            m_timeEdit2->setEnabled(enabled);
        }
        if (m_windowHint != nullptr && !enabled) {
            m_windowHint->hide();
        }
    };

    connect(suffientRb, &QRadioButton::toggled, this, [=](bool checked) {
        defaultRb->setEnabled(checked);
        preferXGRb->setEnabled(checked);
        preferTKRb->setEnabled(checked);
        timeRangeRb->setEnabled(checked);
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kTrainSufficientTicket, checked);
        refreshTimeEditsEnabled();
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
        core::ConfigService &setting = m_configService;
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
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kTrainPreferG, checked);
    });

    checked = setting.value(core::kTrainPreferG, false).value<bool>();
    preferXGRb->setChecked(checked);
    preferXGRb->setFont(font);

    btnGroup2->addButton(preferXGRb);
    vLayout5->addWidget(preferXGRb);

    connect(preferTKRb, &QRadioButton::toggled, this, [this](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kTrainPreferD, checked);
    });
    checked = setting.value(core::kTrainPreferD, false).value<bool>();
    preferTKRb->setChecked(checked);
    preferTKRb->setFont(font);
    btnGroup2->addButton(preferTKRb);
    vLayout5->addWidget(preferTKRb);

    connect(timeRangeRb, &QRadioButton::toggled, this, [this, refreshTimeEditsEnabled](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kTrainPreferTimeRange, checked);
        refreshTimeEditsEnabled();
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
    m_timeEdit1 = timeEdit1;
    m_timeEdit2 = timeEdit2;
    m_windowHint = new QLabel;
    m_windowHint->setObjectName(QStringLiteral("settingsHint"));
    m_windowHint->setWordWrap(true);
    m_windowHint->hide();
    m_windowHintTimer = new QTimer(this);
    m_windowHintTimer->setSingleShot(true);
    m_windowHintTimer->setInterval(5000);
    connect(m_windowHintTimer, &QTimer::timeout, m_windowHint, &QLabel::hide);
    const auto showWindowShiftHint = [this](const QString &text) {
        if (m_windowHint == nullptr) {
            return;
        }
        m_windowHint->setText(text);
        m_windowHint->show();
        m_windowHintTimer->start();
    };
    // 区间规则（夹取、跨日、小时回绕）全在 core::TimeWindow：控件只把两个
    // QTime 交给 DTO，再按规范化结果回填，杜绝 QTime(24, x) 与 endHour=24。
    auto applyWindow = [this, timeEdit1, timeEdit2](const core::TimeWindow &window) {
        const QSignalBlocker b1(timeEdit1);
        const QSignalBlocker b2(timeEdit2);
        timeEdit1->setTime(core::beginTimeOf(window));
        timeEdit2->setTime(core::endTimeOf(window));
        m_configService.setTrainTimeWindow(window);
    };
    connect(timeEdit1, &QDateTimeEdit::timeChanged, this,
            [this, applyWindow, showWindowShiftHint](QTime time) {
        const core::TimeWindow current = m_configService.trainTimeWindow();
        core::TimeWindow next = core::normalizeTimeWindow(
            time.hour(), time.minute(), current.endHour, current.endMinute);
        // 同一天内起点追上终点时把终点顺延一小时（23 点回绕到 0 点）；
        // 已经跨日的区间保持跨日，不让用户改起点时把终点拉回同一天。
        if (!next.crossesMidnight && time >= core::endTimeOf(next)) {
            next = core::normalizeTimeWindow(next.beginHour, next.beginMinute,
                                             core::nextHour(time.hour()), next.endMinute);
            showWindowShiftHint(tr("起点已追上终点，结束时间自动顺延一小时"));
        }
        applyWindow(next);
    });

    connect(timeEdit2, &QDateTimeEdit::timeChanged, this,
            [this, applyWindow, showWindowShiftHint](QTime time) {
        const core::TimeWindow current = m_configService.trainTimeWindow();
        core::TimeWindow next = core::normalizeTimeWindow(
            current.beginHour, current.beginMinute, time.hour(), time.minute());
        if (!next.crossesMidnight && time <= core::beginTimeOf(next)) {
            next = core::normalizeTimeWindow(core::previousHour(time.hour()), next.beginMinute,
                                             next.endHour, next.endMinute);
            showWindowShiftHint(tr("终点早于起点，开始时间自动回退一小时"));
        }
        applyWindow(next);
    });
    // H8：先读恢复值，再用 QSignalBlocker 回填；绝不能先写死 08:00/12:00
    // 触发 timeChanged 把用户偏好覆盖掉。
    timeEdit1->setDisplayFormat(QStringLiteral("HH:mm"));
    timeEdit1->setMaximumTime(QTime(23, 59, 0));
    timeEdit2->setDisplayFormat(QStringLiteral("HH:mm"));
    timeEdit2->setMaximumTime(QTime(23, 59, 0));
    timeEdit2->setMinimumTime(QTime(0, 0, 0));
    const core::TimeWindow restored = m_configService.trainTimeWindow();
    {
        const QSignalBlocker b1(timeEdit1);
        const QSignalBlocker b2(timeEdit2);
        timeEdit1->setTime(core::beginTimeOf(restored));
        timeEdit2->setTime(core::endTimeOf(restored));
    }
    refreshTimeEditsEnabled();

    hLayout2->addWidget(timeEdit1);
    QLabel *label = new QLabel(QStringLiteral("-"));
    hLayout2->addWidget(label);
    hLayout2->addWidget(timeEdit2);
    hLayout2->addWidget(m_windowHint, 1);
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

    // L60：抢票中列表锁定原因 + 策略/时间段修改下一轮生效说明。
    m_lockHint = new QLabel(tr("抢票进行中，车次选择已锁定；提交策略与优先时间段的修改将于下一轮生效"), this);
    m_lockHint->setObjectName(QStringLiteral("grabLockHint"));
    m_lockHint->setWordWrap(true);
    m_lockHint->hide();
    outvLayout->addWidget(m_lockHint);

    // M25：与 SettingDialog 一致标明即时生效，按钮用“完成”而非“确定”。
    QLabel *closeHint = new QLabel(tr("更改即时生效，关闭即可"), this);
    closeHint->setObjectName(QStringLiteral("settingsHint"));
    closeHint->setWordWrap(true);
    outvLayout->addWidget(closeHint);

    QPushButton *pb = new QPushButton(tr("完成"));
    pb->setObjectName(QStringLiteral("primaryButton"));
    pb->setDefault(true);
    pb->setAccessibleName(tr("完成并关闭车次选择"));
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

int TrainNoDialog::candidateCount() const
{
    return m_list ? static_cast<int>(m_list->leftListCount() + m_list->rightListCount()) : 0;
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
    if (!m_selection || m_rendering || m_selfUpdating) {
        return;
    }
    const SelectionSnapshot snap = m_selection->snapshot();
    // 两列内容只由这三份数据决定；乘客/席别/座位等变化同样会发
    // selectionChanged，但那不该重绘车次列表。指纹一致就直接跳过，
    // 避免无谓地遍历 knownTrains 拼 left/right 再走一遍 setContent。
    if (m_hasRendered && m_lastKnownTrains == snap.knownTrains
        && m_lastTrains == snap.trains && m_lastTrainSet == snap.trainSet) {
        return;
    }
    m_rendering = true;
    // 按快照就地刷新：复用现有 item 只改文本和键，不再 clear + 逐条 add。
    // 这样既保住 currentItem（连续移动能接着操作），也避免重建过程中产生
    // 一串列表信号；setContent 是纯输出，不发任何信号。
    QList<QPair<QString, core::TrainIdentifyKey> > left;
    for (auto it = snap.knownTrains.constBegin(); it != snap.knownTrains.constEnd(); ++it) {
        if (snap.trainSet.contains(it.key())) {
            continue;
        }
        left.append(qMakePair(it.value(), it.key()));
    }
    QList<QPair<QString, core::TrainIdentifyKey> > right;
    for (const core::TrainIdentifyKey &key : snap.trains) {
        // L69：本轮结果里已没有该车次时仍保留选中项，但用身份文本兜底显示并追加提示。
        const bool listable = snap.knownTrains.contains(key);
        const QString base = listable ? snap.knownTrains.value(key) : core::trainKeyText(key);
        right.append(qMakePair(listable ? base : base + tr("（本轮无此车次）"), key));
    }
    {
        const QSignalBlocker blocker(m_list);
        TrainKeys::setContent(m_list, left, right);
    }
    if (QListWidget *rightList = m_list->findChild<QListWidget *>(QStringLiteral("doubleListRight"))) {
        const int rows = qMin(rightList->count(), snap.trains.size());
        for (int i = 0; i < rows; ++i) {
            QListWidgetItem *item = rightList->item(i);
            if (item == nullptr) {
                continue;
            }
            const bool listable = snap.knownTrains.contains(snap.trains.at(i));
            if (!listable) {
                // 只标灰提示，不禁用条目——用户仍可把它移回左侧取消选中。
                // M31：改用主题 token，暗色下弱灰 #8A97A8 保持可读。
                item->setForeground(QBrush(app::theme::currentDark()
                    ? QColor(QStringLiteral("#8A97A8")) : QColor(QStringLiteral("#475569"))));
                item->setToolTip(tr("本轮查询结果中无此车次；已保留选中，可移回左侧取消"));
            } else {
                item->setData(Qt::ForegroundRole, QVariant());
                item->setToolTip(item->text());
            }
        }
    }
    // 重绘只是输出：m_rendering 保持到 updateSelectedTips 结束，里面的
    // syncSelection 会直接返回，不会拿刚画出来的列表再反写一次模型——否则
    // "渲染 → 回写 → 模型规范化 → 视图与模型分叉"就重新打开了。
    updateSelectedTips(static_cast<int>(m_list->leftListCount()),
                       static_cast<int>(m_list->rightListCount()));
    m_lastKnownTrains = snap.knownTrains;
    m_lastTrains = snap.trains;
    m_lastTrainSet = snap.trainSet;
    m_hasRendered = true;
    m_rendering = false;
}

void TrainNoDialog::syncSelection()
{
    if (!m_selection || m_rendering) {
        return;
    }
    // 用户在控件里移动条目：把右侧顺序写回模型（只有模型能决定"已选什么"）。
    QList<core::TrainIdentifyKey> list;
    QSet<core::TrainIdentifyKey> set;
    const QList<core::TrainIdentifyKey> keys = TrainKeys::rightListKeys(m_list);
    for (const core::TrainIdentifyKey &key : keys) {
        list.append(key);
        set.insert(key);
    }
    // setTrains 的广播是同步的：这期间把自己标记为通知源，renderFromSnapshot
    // 会跳过，避免拿刚从右列读出的同一份数据再反灌一遍。其他订阅者（表格、
    // 摘要、抢票流程）没有这个标记，照常收到 selectionChanged 刷新。
    // 用 RAII 而不是手写 true/false，保证提前返回或异常时标记能复位。
    const QScopedValueRollback<bool> selfUpdate(m_selfUpdating, true);
    m_selection->setTrains(list, set);
}

void TrainNoDialog::enterGrabTicketMode()
{
    m_list->setDisableEdit();
    if (m_lockHint != nullptr) {
        m_lockHint->show();
    }
    for (QRadioButton *rb : findChildren<QRadioButton *>()) {
        rb->setAttribute(Qt::WA_AlwaysShowToolTips, true);
        rb->setToolTip(tr("策略选项即时保存，当前修改将于下一轮生效（本轮已按快照冻结）"));
    }
    for (QTimeEdit *edit : {m_timeEdit1, m_timeEdit2}) {
        if (edit != nullptr) {
            edit->setAttribute(Qt::WA_AlwaysShowToolTips, true);
            edit->setToolTip(tr("时间段策略修改将于下一轮生效"));
        }
    }
}

void TrainNoDialog::exitGrabTicketMode()
{
    m_list->setEnableEdit();
    if (m_lockHint != nullptr) {
        m_lockHint->hide();
    }
    for (QRadioButton *rb : findChildren<QRadioButton *>()) {
        rb->setToolTip(QString());
    }
    for (QTimeEdit *edit : {m_timeEdit1, m_timeEdit2}) {
        if (edit != nullptr) {
            edit->setToolTip(QString());
        }
    }
}
