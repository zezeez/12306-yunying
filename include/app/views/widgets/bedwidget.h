#ifndef BEDDIAG_H
#define BEDDIAG_H
#include <QObject>
#include <QWidget>
#include <QSpinBox>

enum BedPosition {
    BEDHIGH,  // 上铺
    BEDMIDDLE,  // 中铺
    BEDLOW  // 下铺
};

class BedWidget : public QWidget
{
    Q_OBJECT
public:
    BedWidget(QWidget *wdiget = nullptr);
    ~BedWidget();
    void clearSelectedBeds();
    int getChoosedBeds(enum BedPosition pos);
    // 从快照重绘铺位数量：静默设置三个 SpinBox，不触发 bedsChanged（纯输出）。
    void setChoosedBeds(int high, int middle, int low);

signals:
    // 任一铺位数量变化时发出，供 SeatDialog 转发 seatSelectionChanged，
    // 让选择快照与清单摘要及时反映铺位偏好。
    void bedsChanged();

private:
    QSpinBox *bedNumSbox[3];
};

#endif // BEDDIAG_H
