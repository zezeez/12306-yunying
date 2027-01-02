#include "app/views/dialogs/seatdialog.h"
#include "app/services/layout_metrics.h"
#include "app/services/theme.h"

#include "core/domain/seat_type_catalog.h"
#include "core/domain/literals.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QPixmap>
#include <QIcon>
#include <QLabel>
#include <QComboBox>
#include "app/views/widgets/dpiaware.h"
#define SEATTYPEMAX 5

namespace {

// 座位源图 32×32 配套 64×64 @2x 资源，按控件当前 DPR 选图并回填 DPR。
QPixmap seatPixmap(QWidget *widget, bool chosen)
{
    const QString path = chosen ? _(":/icon/images/choosed_seat.png")
                                : _(":/icon/images/unchoosed_seat.png");
    return app::dpiAwarePixmap(path, widget, 32);
}

// 选座页的展示次序；提交码从席别表按名字取，不再在 switch 里抄一份。
const QStringList &seatTypeNames()
{
    static const QStringList names = {
        _("一等座"), _("二等座"), _("特等座"), _("商务座"), _("优选一等座")
    };
    return names;
}

const QStringList &seatNoLabels()
{
    static const QStringList labels = {
        _("1A"), _("1B"), _("1C"), _("1D"), _("1F"),
        _("2A"), _("2B"), _("2C"), _("2D"), _("2F"),
    };
    return labels;
}

} // namespace

SeatDialog::SeatDialog(QWidget *parent) :
    QDialog(parent)
{
    QVBoxLayout *vlayout;
    QHBoxLayout *hlayout;
    QHBoxLayout *hlayout1;
    QHBoxLayout *hlayout2;
    QStringList desc = {
        _("A"),
        _("B"),
        _("C"),
        _("D"),
        _("F"),
    };
    seatTypeCB = new QComboBox;
    seatTypeCB->addItems(seatTypeNames());
    connect(seatTypeCB, &QComboBox::currentIndexChanged, this, &SeatDialog::showSeatType);

    seatDescLB.resize(10);
    seatVCL.resize(10);
    seatSelected.fill(false, 50);

    hlayout = new QHBoxLayout;
    hlayout->addWidget(seatTypeCB);
    hlayout->addStretch();
    hlayout1 = new QHBoxLayout;
    hlayout1->addStretch();
    // 第一排
    QLabel *label = new QLabel(tr("窗"));
    hlayout1->addWidget(label);
    for (int i = 0; i < 5; i++) {
        seatDescLB[i] = new QLabel(desc[i]);
        seatDescLB[i]->setAlignment(Qt::AlignCenter);
        seatVCL[i] = new ClickLabel;
        seatVCL[i]->setObjectName(QStringLiteral("seatSlot%1").arg(i));
        seatVCL[i]->setAccessibleName(desc[i] + QStringLiteral(" 1排 座位"));
        seatVCL[i]->setAccessibleDescription(QStringLiteral("未选"));
        seatVCL[i]->setProperty("selected", false);
        connect(seatVCL[i], &ClickLabel::clicked, this, [=] () {
            const int index = seatTypeCB->currentIndex();
            if (index < 0 || index >= SEATTYPEMAX) {
                return;
            }
            // 0-9 一等座；10-19 二等座；20-29 特等座；30-39 商务座；40-49 优选一等座
            seatSelected[index * 10 + i] = !seatSelected[index * 10 + i];
            syncSeatVisual();
            updateSelectedTips();
        });
        vlayout = new QVBoxLayout;
        vlayout->addWidget(seatDescLB[i]);
        vlayout->addWidget(seatVCL[i]);
        hlayout1->addLayout(vlayout);
        if (i == 2) {
            QLabel *aisleLabel = new QLabel(tr("过道"));
            hlayout1->addWidget(aisleLabel);
        }
    }
    label = new QLabel(tr("窗"));
    hlayout1->addWidget(label);
    hlayout1->addStretch();
    hlayout2 = new QHBoxLayout;
    hlayout2->addStretch();
    // 第二排
    label = new QLabel(tr("窗"));
    hlayout2->addWidget(label);
    for (int i = 0; i < 5; i++) {
        seatDescLB[i + 5] = new QLabel(desc[i]);
        seatDescLB[i + 5]->setAlignment(Qt::AlignCenter);
        seatVCL[i + 5] = new ClickLabel;
        seatVCL[i + 5]->setObjectName(QStringLiteral("seatSlot%1").arg(i + 5));
        seatVCL[i + 5]->setAccessibleName(desc[i] + QStringLiteral(" 2排 座位"));
        seatVCL[i + 5]->setAccessibleDescription(QStringLiteral("未选"));
        seatVCL[i + 5]->setProperty("selected", false);
        connect(seatVCL[i + 5], &ClickLabel::clicked, this, [=] () {
            const int index = seatTypeCB->currentIndex();
            if (index < 0 || index >= SEATTYPEMAX) {
                return;
            }
            seatSelected[index * 10 + i + 5] = !seatSelected[index * 10 + i + 5];
            syncSeatVisual();
            updateSelectedTips();
        });
        vlayout = new QVBoxLayout;
        vlayout->addWidget(seatDescLB[i + 5]);
        vlayout->addWidget(seatVCL[i + 5]);
        hlayout2->addLayout(vlayout);
        if (i == 2) {
            QLabel *aisleLabel = new QLabel(tr("过道"));
            hlayout2->addWidget(aisleLabel);
        }
    }
    label = new QLabel(tr("窗"));
    hlayout2->addWidget(label);
    hlayout2->addStretch();
    vlayout = new QVBoxLayout;
    vlayout->addLayout(hlayout);
    vlayout->addLayout(hlayout1);
    vlayout->addLayout(hlayout2);
    vlayout->addStretch();

    // 本弹窗为即时写入架构（不改事务语义），按钮写“完成”并提示即时生效，
    // 避免“确定/取消”让用户误以为 Esc/关闭可以撤销。
    QLabel *seatHint = new QLabel(tr("更改即时生效，关闭即可"), this);
    seatHint->setObjectName(QStringLiteral("settingsHint"));
    seatHint->setWordWrap(true);
    vlayout->addWidget(seatHint);

    QHBoxLayout *hLayout1 = new QHBoxLayout;
    hLayout1->addStretch();
    QPushButton *pb = new QPushButton(tr("清空当前席别"));
    pb->setObjectName(QStringLiteral("linkButton"));
    connect(pb, &QPushButton::clicked, this, &SeatDialog::clearCurrentSeatType);
    hLayout1->addWidget(pb);
    pb = new QPushButton(tr("完成"));
    pb->setObjectName(QStringLiteral("primaryButton"));
    pb->setDefault(true);
    pb->setAccessibleName(tr("完成并关闭选座"));
    connect(pb, &QPushButton::clicked, this, &SeatDialog::hide);
    hLayout1->addWidget(pb);
    hLayout1->addStretch();
    vlayout->addLayout(hLayout1);

    setWindowTitle(_("选座/铺"));
    QTabWidget *tabWidget = new QTabWidget;
    QWidget *widget = new QWidget;
    widget->setLayout(vlayout);
    tabWidget->addTab(widget, _("选座"));

    bedWidget = new BedWidget;
    // 铺位数量变化必须转发选择变更，否则清单摘要与快照里的 bed* 停留在旧值。
    connect(bedWidget, &BedWidget::bedsChanged, this, [this]() {
        if (m_updatingFromModel) {
            return;
        }
        refreshSelectionSummary();
        emit seatSelectionChanged();
    });

    QVBoxLayout *vlayout1 = new QVBoxLayout;
    vlayout1->addWidget(bedWidget);

    QLabel *bedHint = new QLabel(tr("更改即时生效，关闭即可"), this);
    bedHint->setObjectName(QStringLiteral("settingsHint"));
    bedHint->setWordWrap(true);
    vlayout1->addWidget(bedHint);

    hlayout1 = new QHBoxLayout;
    hlayout1->addStretch();
    pb = new QPushButton;
    pb->setText(_("清空铺位"));
    pb->setObjectName(QStringLiteral("linkButton"));
    connect(pb, &QPushButton::clicked, this, &SeatDialog::clearSelectedBeds);
    hlayout1->addWidget(pb);
    pb = new QPushButton;
    pb->setText(_("完成"));
    pb->setObjectName(QStringLiteral("primaryButton"));
    pb->setDefault(true);
    pb->setAccessibleName(tr("完成并关闭选铺"));
    connect(pb, &QPushButton::clicked, this, &SeatDialog::hide);
    hlayout1->addWidget(pb);
    hlayout1->addStretch();
    vlayout1->addLayout(hlayout1);

    widget = new QWidget;
    widget->setLayout(vlayout1);
    tabWidget->addTab(widget, _("选铺"));
    tabWidget->setCurrentIndex(0);

    // 弹窗内已选汇总固定在底部，切换席别/选座时实时刷新。
    m_summaryLabel = new QLabel;
    m_summaryLabel->setObjectName(QStringLiteral("seatSummaryLabel"));
    m_summaryLabel->setWordWrap(true);

    // 抢票中锁定提示。放在对话框主布局底部，默认隐藏。
    m_lockHint = new QLabel(_("抢票进行中，选择已锁定；请先停止抢票再修改"));
    m_lockHint->setObjectName(QStringLiteral("grabLockHint"));
    m_lockHint->setWordWrap(true);
    m_lockHint->hide();

    QVBoxLayout *rootLayout = new QVBoxLayout;
    hlayout = new QHBoxLayout;
    hlayout->addWidget(tabWidget);
    rootLayout->addLayout(hlayout);
    rootLayout->addWidget(m_summaryLabel);
    rootLayout->addWidget(m_lockHint);
    setLayout(rootLayout);
    // 初始席别放在整棵控件树挂进对话框之后再设置：setCurrentIndex(1) 会触发
    // showSeatType() 对 seatSlot*/描述 QLabel 调 setVisible()；若此时控件尚无父对象，
    // Qt 会把它们当顶层窗口设几何，被 QSS 最小宽度顶回并刷出 20 条 setGeometry 警告。
    seatTypeCB->setCurrentIndex(1);
    resize(app::ui::kSeatDialogWidth, app::ui::kSeatDialogHeight);
    syncSeatVisual();
    refreshSelectionSummary();
    refreshSeatTypeCounts();
}

void SeatDialog::enterGrabTicketMode()
{
    // 禁用所有选座/选铺/清空入口，并给出可见原因，避免"双击静默失效"。
    seatTypeCB->setEnabled(false);
    for (ClickLabel *seat : seatVCL) {
        if (seat != nullptr) {
            seat->setEnabled(false);
        }
    }
    if (bedWidget != nullptr) {
        bedWidget->setEnabled(false);
    }
    for (QPushButton *button : findChildren<QPushButton *>()) {
        // 「完成」只是关闭弹窗，不改变选择，抢票期间必须保持可点。
        if (button->text() == tr("完成")
            || button->objectName() == QLatin1String("primaryButton")) {
            continue;
        }
        button->setEnabled(false);
    }
    if (m_lockHint != nullptr) {
        m_lockHint->show();
    }
}

void SeatDialog::exitGrabTicketMode()
{
    seatTypeCB->setEnabled(true);
    for (ClickLabel *seat : seatVCL) {
        if (seat != nullptr) {
            seat->setEnabled(true);
        }
    }
    if (bedWidget != nullptr) {
        bedWidget->setEnabled(true);
    }
    for (QPushButton *button : findChildren<QPushButton *>()) {
        if (button->text() == tr("完成")
            || button->objectName() == QLatin1String("primaryButton")) {
            continue;
        }
        button->setEnabled(true);
    }
    if (m_lockHint != nullptr) {
        m_lockHint->hide();
    }
}

SeatDialog::~SeatDialog()
{

}

void SeatDialog::showSeatType(int index)
{
    for (int i = 0; i < 10; i++) {
        bool visible = true;
        switch (index) {
        case 0: // 一等座：原布局 1/6 座位格不显示
        case 4: // 优选一等座
            visible = (i != 1 && i != 6);
            break;
        case 1: // 二等座
            visible = true;
            break;
        case 2: // 特等座
        case 3: // 商务座
            visible = (i != 1 && i != 6 && i != 3 && i != 8);
            break;
        default:
            visible = false;
            break;
        }
        seatVCL[i]->setVisible(visible);
        seatDescLB[i]->setVisible(visible);
    }
    syncSeatVisual();
}

void SeatDialog::syncSeatVisual()
{
    const int typeIndex = seatTypeCB->currentIndex();
    for (int i = 0; i < 10; ++i) {
        ClickLabel *seat = seatVCL.value(i);
        if (seat == nullptr) {
            continue;
        }
        const bool chosen = typeIndex >= 0 && typeIndex < SEATTYPEMAX
                            && seatSelected.value(typeIndex * 10 + i, false);
        seat->setPixmap(seatPixmap(seat, chosen));
        seat->setProperty("selected", chosen);
        seat->setAccessibleDescription(chosen ? tr("已选") : tr("未选"));
        app::theme::repolish(seat);
        seat->update();
    }
}

int SeatDialog::selectedSeatCount() const
{
    int max = 0, t = 0;
    for (int i = 0; i < SEATTYPEMAX; i ++) {
        t = 0;
        for (int j = 0; j < 10; j++) {
            t += seatSelected[i * 10 + j];
        }
        max = t > max ? t : max;
    }
    return max;
}

int SeatDialog::selectedBedCount() const
{
    if (bedWidget == nullptr) {
        return 0;
    }
    return bedWidget->getChoosedBeds(BEDHIGH)
         + bedWidget->getChoosedBeds(BEDMIDDLE)
         + bedWidget->getChoosedBeds(BEDLOW);
}

void SeatDialog::updateSelectedTips()
{
    // 只报告"选了几座"；"占乘客总数的几分之几"由 SelectionPanel::refreshSeatTips() 合成。
    refreshSelectionSummary();
    refreshSeatTypeCounts();
    emit seatSelectionChanged();
}

void SeatDialog::refreshSelectionSummary()
{
    if (m_summaryLabel == nullptr) {
        return;
    }
    const QStringList &names = seatTypeNames();
    QStringList parts;
    for (int t = 0; t < SEATTYPEMAX && t < names.size(); ++t) {
        int count = 0;
        for (int j = 0; j < 10; ++j) {
            if (seatSelected[t * 10 + j]) {
                ++count;
            }
        }
        if (count > 0) {
            parts.append(QStringLiteral("%1 %2席").arg(names[t]).arg(count));
        }
    }
    const int beds = selectedBedCount();
    if (beds > 0) {
        parts.append(QStringLiteral("%1 %2铺").arg(_("铺位")).arg(beds));
    }
    if (m_passengerCount > 0) {
        const int chosen = selectedSeatCount();
        parts.prepend(tr("已选 %1/%2 人").arg(chosen).arg(m_passengerCount));
        if (chosen > m_passengerCount) {
            parts.append(tr("座位数超出乘车人数，超出部分将忽略"));
        }
    }
    m_summaryLabel->setText(parts.isEmpty()
                                ? _("当前未选择座位或铺位")
                                : parts.join(_(" · ")));
}

void SeatDialog::setPassengerCount(int count)
{
    m_passengerCount = qMax(0, count);
    refreshSelectionSummary();
}

void SeatDialog::refreshSeatTypeCounts()
{
    // 席别下拉项带已选数：0 项不显示计数，避免常态视觉噪音。
    const QStringList &names = seatTypeNames();
    const int current = seatTypeCB->currentIndex();
    for (int t = 0; t < SEATTYPEMAX && t < names.size(); ++t) {
        int count = 0;
        for (int j = 0; j < 10; ++j) {
            if (seatSelected[t * 10 + j]) {
                ++count;
            }
        }
        const QString text = count > 0 ? QStringLiteral("%1 (%2)").arg(names[t]).arg(count)
                                       : names[t];
        if (seatTypeCB->itemText(t) != text) {
            seatTypeCB->setItemText(t, text);
        }
    }
    const QSignalBlocker blocker(seatTypeCB);
    seatTypeCB->setCurrentIndex(current);
}

void SeatDialog::clearCurrentSeatType()
{
    const int index = seatTypeCB->currentIndex();
    if (index < 0 || index >= SEATTYPEMAX) {
        return;
    }
    for (int j = 0; j < 10; ++j) {
        seatSelected[index * 10 + j] = false;
    }
    // 先复位全部视觉/无障碍状态（由 showSeatType → syncSeatVisual 统一重算），其它席别选择不动。
    showSeatType(index);
    updateSelectedTips();
}

void SeatDialog::clearSelectedBeds()
{
    bedWidget->clearSelectedBeds();
}

QString SeatDialog::getChoosedSeats(QChar seatType)
{
    int offset = -1;
    const QStringList &names = seatTypeNames();
    for (int i = 0; i < names.size(); ++i) {
        if (seatType == core::SeatTypeCatalog::submitCodeOfName(names[i])) {
            offset = i * 10;
            break;
        }
    }
    if (offset < 0) {
        return QString();
    }
    const QStringList &seatNo = seatNoLabels();
    QString selectedSeat;

    for (int i = 0; i < 10; i++) {
        if (seatSelected[i + offset]) {
            selectedSeat.append(seatNo[i]);
        }
    }
    return selectedSeat;
}

int SeatDialog::getChoosedBeds(enum BedPosition pos)
{
    return bedWidget->getChoosedBeds(pos);
}

void SeatDialog::applyFromSnapshot(const QMap<QChar, app::SeatChoice> &choices)
{
    // 纯输出：会话切换/模型被外部清空后，对话框必须跟着回到空态，
    // 且不得把这次重绘当成用户编辑再写回模型。
    m_updatingFromModel = true;
    seatSelected.fill(false, 50);
    const QStringList &names = seatTypeNames();
    const QStringList &seatNo = seatNoLabels();
    for (int t = 0; t < SEATTYPEMAX && t < names.size(); ++t) {
        const QChar code = core::SeatTypeCatalog::submitCodeOfName(names[t]);
        const QString seats = choices.value(code).seats;
        for (int i = 0; i < 10; ++i) {
            if (seats.contains(seatNo.at(i))) {
                seatSelected[t * 10 + i] = true;
            }
        }
    }
    const app::SeatChoice bedChoice = choices.isEmpty()
        ? app::SeatChoice() : choices.constBegin().value();
    if (bedWidget != nullptr) {
        bedWidget->setChoosedBeds(bedChoice.bedHigh, bedChoice.bedMiddle, bedChoice.bedLow);
    }
    syncSeatVisual();
    refreshSelectionSummary();
    refreshSeatTypeCounts();
    m_updatingFromModel = false;
}
