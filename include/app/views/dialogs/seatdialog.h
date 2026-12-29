#ifndef SEATDIALOG_H
#define SEATDIALOG_H
#include <QObject>
#include <QDialog>
#include <QVector>
#include <QComboBox>
#include <QLabel>
#include "app/views/widgets/customlabel.h"
#include "app/views/widgets/bedwidget.h"
#include "app/state/selection_io.h"

class SeatDialog : public QDialog
{
    Q_OBJECT
public:
    SeatDialog(QWidget *parent = nullptr);
    ~SeatDialog();
    void showSeatType(int index);
    void updateSelectedTips();
    // 当前已选座位数（各席别取最大值）。乘客数不归本对话框管。
    int selectedSeatCount() const;
    int selectedBedCount() const;
    // P1-22：只清当前席别（不再静默清空全部）。
    void clearCurrentSeatType();
    void clearSelectedBeds();
    QString getChoosedSeats(QChar seatType);
    int getChoosedBeds(enum BedPosition pos);
    // P1-16：抢票中选择冻结——禁用选座/选铺/清空并显示琥珀色提示行。
    void enterGrabTicketMode();
    void exitGrabTicketMode();
    // 传入当前乘车人数：弹窗内显示 "已选 x/N" 并对超出人数给出可见提示。
    void setPassengerCount(int count);
    // 从 SelectionModel 快照重绘座位/铺位：纯输出，不发 seatSelectionChanged，
    // 避免"模型 → 对话框 → 模型"的回灌循环。
    void applyFromSnapshot(const QMap<QChar, app::SeatChoice> &choices);

signals:
    // 已选座数变化：主窗口据此拼"已选 x/乘客数"并写标签。
    void seatSelectionChanged();

private:
    // P1-22：弹窗内已选汇总 + 席别下拉项带已选数。
    void refreshSelectionSummary();
    void refreshSeatTypeCounts();
    // M22：把当前席别的模型选中态同步到 10 个座位格的图标、selected 属性、
    // 无障碍描述与 QSS polish（点击/切席别/清空共用单一出口）。
    void syncSeatVisual();

    QVector<QPair<QChar, QVector<int>>> seatsVec;
    QComboBox *seatTypeCB;
    QVector<QLabel *> seatDescLB;
    QVector<ClickLabel *> seatVCL;
    QVector<bool> seatSelected;
    BedWidget *bedWidget;
    QLabel *m_lockHint = nullptr;      // P1-16：抢票中锁定提示行
    QLabel *m_summaryLabel = nullptr;  // P1-22：已选汇总
    int m_passengerCount = 0;
    bool m_updatingFromModel = false;  // 快照重绘期间屏蔽回灌
};

#endif // SEATDIALOG_H
