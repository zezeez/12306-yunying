#include "app/views/dialogs/seattypedialog.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/domain/literals.h"
#include "core/domain/query_date.h"
#include "core/config/appconfig.h"
#include "core/domain/seat_type_catalog.h"
#include "core/session/sessiondata.h"
#include "app/state/selectionmodel.h"
#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QRadioButton>
#include <QButtonGroup>
#include <QTimer>
#include <QPainter>

SeatTypeDialog::SeatTypeDialog(SelectionModel *selection, const ConfigData *config,
                               core::ConfigService &configService, QWidget *parent) :
    QDialog(parent)
    , m_configService(configService)
{
    m_selection = selection;
    m_config = config;
    dListWidget = new DoubleListWidget;
}

SeatTypeDialog::~SeatTypeDialog()
{
}

void SeatTypeDialog::setUp()
{
    // 回填已选席别、给单选按钮设初值都会触发信号回调。初始化阶段只同步模型，
    // 不把控件初值写回磁盘。
    core::ConfigService::ConfigWriteGuard writeGuard;

    dListWidget->setListMinimumWidth(100);
    // dListWidget->setListMinimumHeight(210);
    dListWidget->setLeftTitle(tr("未选中席别："));
    dListWidget->setRightTitle(tr("已选中席别："));

    // 席别名单来自 core::SeatTypeCatalog（唯一事实表），不再在界面里另抄一份。
    // 失效场景：这里硬编码 12 项，漏掉了「软座」：软座在表格和算法里都支持，
    // 用户却在界面上勾不到——两份名单漂移已经发生过一次。
    const QStringList seatTypeList = core::SeatTypeCatalog::selectableSeatNames();

    for (const QString &seatType : seatTypeList) {
        dListWidget->addLeftItem(seatType, Qt::MatchExactly);
    }
    dListWidget->setLeftCurrentRow(0);

    core::ConfigService &setting = m_configService;
    QList<QString> selSeatTypeList = setting.value(core::kSeatTypeSelectedSeatType).toStringList();
    for (auto &seatType : selSeatTypeList) {
        dListWidget->moveLeftItemToRight(seatType, Qt::MatchExactly);
    }
    QString tips = tr("已选%1/%2").arg(dListWidget->rightListCount())
                                 .arg(dListWidget->leftListCount() + dListWidget->rightListCount());
    emit selectedTipsChanged(tips);

    connect(dListWidget, &DoubleListWidget::listCountChanged, this, &SeatTypeDialog::updateSelectedTips);
    // 上移/下移只改顺序，不发 listCountChanged；必须单独接 listOrderChanged，
    // 才能把新顺序写回选择模型与持久化配置，否则抢票确认栏与 SeatAllocator 仍按旧顺序执行。
    connect(dListWidget, &DoubleListWidget::listOrderChanged, this, [this]() {
        updateSelectedTips(static_cast<int>(dListWidget->leftListCount()),
                           static_cast<int>(dListWidget->rightListCount()));
    });
    syncSelection();

#if 0
    QImage *image = new QImage(32, 32, QImage::Format_RGB32);

    QPainter painter(image); // 创建一个绘制器并将它与 Image 关联起来
    painter.setRenderHint(QPainter::Antialiasing);  // 抗锯齿
    painter.setRenderHints(QPainter::SmoothPixmapTransform);  // 平滑像素图变换

    // painter.drawRoundedRect(0, 0, 32, 32, 50, 50);
    painter.fillRect(image->rect(), QBrush(QColor(255,127,36))); // 橙色
    // painter.fillRect(image->rect(), QBrush(QColor(255,153,51))); // 淡橙色
    // painter.fillRect(image->rect(), QBrush(Qt::red)); // 红色
    // painter.fillRect(image->rect(), QBrush(QColor(0,205,205))); // cyan
    // painter.fillRect(image->rect(), QBrush(QColor(0,139,139)));

    // QPen pen(Qt::white, 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    QPen pen(Qt::white, 1);
    painter.setPen(pen);

    // painter.drawLine(50, 250, 200, 100);  // 绘制直线
    // painter.drawRect(0, 0, 15, 15);  // 绘制矩形
    // painter.drawEllipse(250, 50, 100, 150);  // 绘制椭圆
    QFont font;
    font.setPointSize(18);
    font.setFamily("文泉驿点阵正黑");
    // font.setBold(true);
    painter.setFont(font);

    QString text = tr("动");
    QRect rect = painter.boundingRect(1, 1, 32, 32, Qt::AlignCenter, text);

    painter.drawText(rect, text);


    painter.end();    // 和上面一样，必须要调用 end() 结束绘画
    image->save("1.ico", "ICO");
    delete image;
#endif

    QVBoxLayout *outvLayout = new QVBoxLayout;
    outvLayout->addWidget(dListWidget);

    QVBoxLayout *vLayout4 = new QVBoxLayout;
    QButtonGroup *btnGroup = new QButtonGroup(this);
    QRadioButton *rb = new QRadioButton(tr("按选中席别的顺序提交"));
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kSeatTypeStrictSeatType, checked);
    });
    bool checked = setting.value(core::kSeatTypeStrictSeatType, false).value<bool>();
    rb->setChecked(checked);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    rb = new QRadioButton(tr("余票充足的席别优先提交"));
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kSeatTypeSufficientSeatType, checked);
    });
    checked = setting.value(core::kSeatTypeSufficientSeatType, false).value<bool>();
    rb->setChecked(checked);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    rb = new QRadioButton(tr("余票充足时价格低的席别优先提交"));
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kSeatTypePriceLowSufficient, checked);
    });
    checked = setting.value(core::kSeatTypePriceLowSufficient, true).value<bool>();
    rb->setChecked(checked);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    // rb->setChecked(true);
    rb = new QRadioButton(tr("价格低的席别优先提交"));
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kSeatTypePriceLowSeatType, checked);
    });
    checked = setting.value(core::kSeatTypePriceLowSeatType, false).value<bool>();
    rb->setChecked(checked);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);
    rb = new QRadioButton(tr("价格高的席别优先提交"));
    connect(rb, &QRadioButton::toggled, this, [&](bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kSeatTypePriceHighSeatType, checked);
    });
    checked = setting.value(core::kSeatTypePriceHighSeatType, false).value<bool>();
    rb->setChecked(checked);
    btnGroup->addButton(rb);
    vLayout4->addWidget(rb);

    outvLayout->addLayout(vLayout4);

    // 抢票中席别锁定提示与策略下一轮生效说明。
    m_lockHint = new QLabel(tr("抢票进行中，席别选择已锁定；席别策略的修改将于下一轮生效"), this);
    m_lockHint->setObjectName(QStringLiteral("grabLockHint"));
    m_lockHint->setWordWrap(true);
    m_lockHint->hide();
    outvLayout->addWidget(m_lockHint);

    // initDc 学生票 ticket_seat_codeMap['3'] 只允许一等座/二等座。
    m_studentHint = new QLabel(this);
    m_studentHint->setObjectName(QStringLiteral("studentTicketHint"));
    m_studentHint->setWordWrap(true);
    m_studentHint->hide();
    outvLayout->addWidget(m_studentHint);

    // 即时生效弹窗改文案“完成”+ settingsHint，不提供“取消”误导撤销预期。
    QLabel *closeHint = new QLabel(tr("更改即时生效，关闭即可"), this);
    closeHint->setObjectName(QStringLiteral("settingsHint"));
    closeHint->setWordWrap(true);
    outvLayout->addWidget(closeHint);

    QPushButton *pb = new QPushButton(tr("完成"));
    pb->setObjectName(QStringLiteral("primaryButton"));
    pb->setDefault(true);
    pb->setAccessibleName(tr("完成并关闭席别选择"));
    connect(pb, &QPushButton::clicked, this, [this]() {
        // 关闭前再同步一次，兜住任何绕过列表信号的程序化改动。
        syncSelection();
        persistSelection();
        hide();
    });
    QHBoxLayout *hLayout1 = new QHBoxLayout;
    hLayout1->addStretch();
    hLayout1->addWidget(pb);
    hLayout1->addStretch();

    outvLayout->addLayout(hLayout1);

    setLayout(outvLayout);
    setWindowTitle(tr("选择席别"));
}

void SeatTypeDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refreshStudentTicketHint();
}

void SeatTypeDialog::refreshStudentTicketHint()
{
    if (m_studentHint == nullptr || m_config == nullptr) {
        return;
    }
    const bool studentTicket = core::studentTicketEnabled(
        m_configService.studentTicket(), m_config->getUserConfig().tourDate);
    if (!studentTicket) {
        m_studentHint->hide();
        return;
    }
    const QStringList allowed = core::SeatTypeCatalog::studentTicketSelectableSeatNames();
    m_studentHint->setText(tr("学生票模式仅支持 %1，其它席别不会提交。")
                               .arg(allowed.join(QStringLiteral("、"))));
    m_studentHint->show();
}

int SeatTypeDialog::candidateCount() const
{
    return static_cast<int>(dListWidget->leftListCount() + dListWidget->rightListCount());
}

void SeatTypeDialog::updateSelectedTips(int leftCount, int rightCount)
{
    if (m_updatingFromModel) {
        return;
    }
    QString tips = tr("已选%1/%2").arg(rightCount).arg(leftCount + rightCount);
    emit selectedTipsChanged(tips);
    syncSelection();
    persistSelection();
}

void SeatTypeDialog::renderFromSnapshot(const QList<QString> &selected)
{
    if (dListWidget == nullptr || m_updatingFromModel) {
        return;
    }
    m_updatingFromModel = true;
    QList<QPair<QString, QVariant>> left;
    QList<QPair<QString, QVariant>> right;
    for (const QString &name : core::SeatTypeCatalog::selectableSeatNames()) {
        if (selected.contains(name)) {
            right.append(qMakePair(name, QVariant()));
        } else {
            left.append(qMakePair(name, QVariant()));
        }
    }
    dListWidget->setContent(left, right);
    emit selectedTipsChanged(tr("已选%1/%2").arg(right.size()).arg(left.size() + right.size()));
    m_updatingFromModel = false;
}

void SeatTypeDialog::persistSelection()
{
    if (!m_selection) {
        return;
    }
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kSeatTypeSelectedSeatType, m_selection->seatTypes().toList());
}

void SeatTypeDialog::syncSelection()
{
    if (!m_selection) {
        return;
    }
    QList<QString> types;
    const auto &rightItems = dListWidget->rightListContent();
    for (const QString &item : rightItems) {
        types.append(item);
    }
    m_selection->setSeatTypes(types);
}

void SeatTypeDialog::enterGrabTicketMode()
{
    dListWidget->setDisableEdit();
    if (m_lockHint != nullptr) {
        m_lockHint->show();
    }
    for (QRadioButton *rb : findChildren<QRadioButton *>()) {
        rb->setAttribute(Qt::WA_AlwaysShowToolTips, true);
        rb->setToolTip(tr("策略选项即时保存，当前修改将于下一轮生效（本轮已按快照冻结）"));
    }
}

void SeatTypeDialog::exitGrabTicketMode()
{
    dListWidget->setEnableEdit();
    if (m_lockHint != nullptr) {
        m_lockHint->hide();
    }
    for (QRadioButton *rb : findChildren<QRadioButton *>()) {
        rb->setToolTip(QString());
    }
}
