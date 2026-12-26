#ifndef BARCHART_H
#define BARCHART_H
#include <QDialog>
#include <QVector>
#include <QBarSet>
#include <QBarSeries>
#include <QChart>
#include <QChartView>
#include <QBarCategoryAxis>
#include <QValueAxis>
#include <QQueue>

class QLabel;

class BarChartView : public QDialog
{
    Q_OBJECT
public:
    BarChartView(QWidget *parent = nullptr);
    ~BarChartView();
    void update(QVector<int> &data);
private:
    // P1-35：悬停读数 + 按时间段逐行显示的说明文字（M29）。
    void showBarTooltip(bool hovered, int index, QBarSet *barset);
    void refreshSummary();

    QVector<QBarSet *> dataSet;
    QBarSeries *series;
    QBarCategoryAxis *axisX;
    QValueAxis *axisY;
    QChart *chart;
    QChartView *view;
    QLabel *m_summaryLabel = nullptr;
    int valueMax;
    int valueMaxIndex;
};

#endif // BARCHART_H
