#ifndef SEATDIALOG_H
#define SEATDIALOG_H
#include <QObject>
#include <QDialog>
#include <QVector>
#include <QComboBox>
#include <QLabel>
#include "app/views/widgets/customlabel.h"
#include "app/views/widgets/bedwidget.h"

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
    void clearSelectedSeats();
    void clearSelectedBeds();
    QString getChoosedSeats(QChar seatType);
    int getChoosedBeds(enum BedPosition pos);

signals:
    // 已选座数变化：主窗口据此拼"已选 x/乘客数"并写标签。
    void seatSelectionChanged();

private:
    QVector<QPair<QChar, QVector<int>>> seatsVec;
    QComboBox *seatTypeCB;
    QVector<QLabel *> seatDescLB;
    QVector<ClickLabel *> seatVCL;
    QVector<bool> seatSelected;
    BedWidget *bedWidget;
};

#endif // SEATDIALOG_H
