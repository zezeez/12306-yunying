#include "app/views/dialogs/seatdialog.h"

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
#define SEATTYPEMAX 5

namespace {

// M33：座位源图 32×32，按控件当前 DPR 请求对应物理像素并回填 DPR，避免高 DPI 下按 1x 模糊拉伸。
QPixmap seatPixmap(QWidget *widget, bool chosen)
{
    const QString path = chosen ? _(":/icon/images/choosed_seat.png")
                                : _(":/icon/images/unchoosed_seat.png");
    const qreal ratio = widget != nullptr && widget->devicePixelRatioF() > 0
        ? widget->devicePixelRatioF() : 1.0;
    const int pixelSize = qMax(1, qRound(32 * ratio));
    QPixmap px = QIcon(path).pixmap(QSize(pixelSize, pixelSize), QIcon::Normal, QIcon::Off);
    px.setDevicePixelRatio(ratio);
    return px;
}

// 选座页的展示次序；提交码从席别表按名字取，不再在 switch 里抄一份。
const QStringList &seatTypeNames()
{
    static const QStringList names = {
        _("一等座"), _("二等座"), _("特等座"), _("商务座"), _("优选一等座")
    };
    return names;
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
        seatVCL[i]->setAccessibleName(desc[i] + QStringLiteral(" 1排 座位"));
        seatVCL[i]->setAccessibleDescription(QStringLiteral("未选"));
        connect(seatVCL[i], &ClickLabel::clicked, this, [=] () {
            QPixmap px;
            int index = seatTypeCB->currentIndex();
            Q_ASSERT(index < SEATTYPEMAX);
            seatSelected[index * 10 + i] = !seatSelected[index * 10 + i];
            // 0-9 一等座
            // 10-19 二等座
            // 20-29 特等座
            // 30-39 商务座
            // 40-49 优选一等座
            const bool chosen = seatSelected[index * 10 + i];
            px = seatPixmap(seatVCL[i], chosen);
            seatVCL[i]->setPixmap(px);
            seatVCL[i]->setProperty("selected", chosen);
            seatVCL[i]->setAccessibleDescription(chosen ? tr("已选") : tr("未选"));
            seatVCL[i]->style()->unpolish(seatVCL[i]);
            seatVCL[i]->style()->polish(seatVCL[i]);
            updateSelectedTips();
        });
        vlayout = new QVBoxLayout;
        vlayout->addWidget(seatDescLB[i]);
        vlayout->addWidget(seatVCL[i]);
        hlayout1->addLayout(vlayout);
        if (i == 2) {
            QLabel *label = new QLabel(tr("过道"));
            hlayout1->addWidget(label);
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
        seatVCL[i + 5]->setAccessibleName(desc[i] + QStringLiteral(" 2排 座位"));
        seatVCL[i + 5]->setAccessibleDescription(QStringLiteral("未选"));
        connect(seatVCL[i + 5], &ClickLabel::clicked, this, [=] () {
            QPixmap px;
            int index = seatTypeCB->currentIndex();
            Q_ASSERT(index < SEATTYPEMAX);
            seatSelected[index * 10 + i + 5] = !seatSelected[index * 10 + i + 5];
            // 0-9 一等座
            // 10-19 二等座
            // 20-29 特等座
            // 30-39 商务座
            // 40-49 优选一等座
            const bool chosen = seatSelected[index * 10 + i + 5];
            px = seatPixmap(seatVCL[i + 5], chosen);
            seatVCL[i + 5]->setPixmap(px);
            seatVCL[i + 5]->setProperty("selected", chosen);
            seatVCL[i + 5]->setAccessibleDescription(chosen ? tr("已选") : tr("未选"));
            seatVCL[i + 5]->style()->unpolish(seatVCL[i + 5]);
            seatVCL[i + 5]->style()->polish(seatVCL[i + 5]);
            updateSelectedTips();
        });
        vlayout = new QVBoxLayout;
        vlayout->addWidget(seatDescLB[i + 5]);
        vlayout->addWidget(seatVCL[i + 5]);
        hlayout2->addLayout(vlayout);
        if (i == 2) {
            QLabel *label = new QLabel(tr("过道"));
            hlayout2->addWidget(label);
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

    // P1-22：清空只清当前席别、扁平次级放左；确定为主按钮并 setDefault。
    QHBoxLayout *hLayout1 = new QHBoxLayout;
    hLayout1->addStretch();
    QPushButton *pb = new QPushButton(tr("清空当前席别"));
    pb->setObjectName(QStringLiteral("linkButton"));
    connect(pb, &QPushButton::clicked, this, &SeatDialog::clearCurrentSeatType);
    hLayout1->addWidget(pb);
    pb = new QPushButton(tr("确定"));
    pb->setObjectName(QStringLiteral("primaryButton"));
    pb->setDefault(true);
    connect(pb, &QPushButton::clicked, this, &SeatDialog::hide);
    hLayout1->addWidget(pb);
    hLayout1->addStretch();
    vlayout->addLayout(hLayout1);

    seatTypeCB->setCurrentIndex(1);

    setWindowTitle(_("选座/铺"));
    QTabWidget *tabWidget = new QTabWidget;
    QWidget *widget = new QWidget;
    widget->setLayout(vlayout);
    tabWidget->addTab(widget, _("选座"));

    bedWidget = new BedWidget;
    // 铺位数量变化必须转发选择变更，否则清单摘要与快照里的 bed* 停留在旧值。
    connect(bedWidget, &BedWidget::bedsChanged, this, [this]() {
        refreshSelectionSummary();
        emit seatSelectionChanged();
    });

    QVBoxLayout *vlayout1 = new QVBoxLayout;
    vlayout1->addWidget(bedWidget);

    hlayout1 = new QHBoxLayout;
    hlayout1->addStretch();
    pb = new QPushButton;
    pb->setText(_("清空铺位"));
    pb->setObjectName(QStringLiteral("linkButton"));
    connect(pb, &QPushButton::clicked, this, &SeatDialog::clearSelectedBeds);
    hlayout1->addWidget(pb);
    pb = new QPushButton;
    pb->setText(_("确定"));
    pb->setObjectName(QStringLiteral("primaryButton"));
    pb->setDefault(true);
    connect(pb, &QPushButton::clicked, this, &SeatDialog::hide);
    hlayout1->addWidget(pb);
    hlayout1->addStretch();
    vlayout1->addLayout(hlayout1);

    widget = new QWidget;
    widget->setLayout(vlayout1);
    tabWidget->addTab(widget, _("选铺"));
    tabWidget->setCurrentIndex(0);

    // P1-22：弹窗内已选汇总固定在底部，切换席别/选座时实时刷新。
    m_summaryLabel = new QLabel;
    m_summaryLabel->setObjectName(QStringLiteral("seatSummaryLabel"));
    m_summaryLabel->setWordWrap(true);

    // P1-16：抢票中锁定提示。放在对话框主布局底部，默认隐藏。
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
    resize(300, 280);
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
    const QPixmap px = seatPixmap(this, false);
    const QPixmap px2 = seatPixmap(this, true);

    for (int i = 0; i < seatVCL.size(); i++) {
        seatVCL[i]->hide();
        seatDescLB[i]->hide();
    }
    switch (index) {
    // 一等座
    case 0:
        for (int i = 0; i < 10; i++) {
            if (i != 1 && i != 6) {
                if (seatSelected[i]) {
                    seatVCL[i]->setPixmap(px2);
                } else {
                    seatVCL[i]->setPixmap(px);
                }
                seatVCL[i]->show();
                seatDescLB[i]->show();
            }
        }
        break;
    // 二等座
    case 1:
        for (int i = 0; i < 10; i++) {
            if (seatSelected[i + 10]) {
                seatVCL[i]->setPixmap(px2);
            } else {
                seatVCL[i]->setPixmap(px);
            }
            seatVCL[i]->show();
            seatDescLB[i]->show();
        }
        break;
    // 特等座
    case 2:
        for (int i = 0; i < 10; i++) {
            if (i != 1 && i != 6 &&
                i != 3 && i != 8) {
                if (seatSelected[i + 20]) {
                    seatVCL[i]->setPixmap(px2);
                } else {
                    seatVCL[i]->setPixmap(px);
                }
                seatVCL[i]->show();
                seatDescLB[i]->show();
            }
        }
        break;
    // 商务座
    case 3:
        for (int i = 0; i < 10; i++) {
            if (i != 1 && i != 6 &&
                i != 3 && i != 8) {
                if (seatSelected[i + 30]) {
                    seatVCL[i]->setPixmap(px2);
                } else {
                    seatVCL[i]->setPixmap(px);
                }
                seatVCL[i]->show();
                seatDescLB[i]->show();
            }
        }
        break;
    // 优选一等座
    case 4:
        for (int i = 0; i < 10; i++) {
            if (i != 1 && i != 6) {
                if (seatSelected[i + 40]) {
                    seatVCL[i]->setPixmap(px2);
                } else {
                    seatVCL[i]->setPixmap(px);
                }
                seatVCL[i]->show();
                seatDescLB[i]->show();
            }
        }
        break;
    default:
        break;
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
    // 只重绘当前页的座位格；其它席别的选择不动。
    showSeatType(index);
    updateSelectedTips();
}

void SeatDialog::clearSelectedSeats()
{
    const QPixmap px = seatPixmap(this, false);

    for (int i = 0; i < 10; i++) {
        seatSelected[i] = false;
        seatVCL[i]->setPixmap(px);
    }
    for (int i = 10; i < 50; i++) {
        seatSelected[i] = false;
    }
    showSeatType(seatTypeCB->currentIndex());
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
    const QStringList seatNo = {
        _("1A"),
        _("1B"),
        _("1C"),
        _("1D"),
        _("1F"),
        _("2A"),
        _("2B"),
        _("2C"),
        _("2D"),
        _("2F"),
    };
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
