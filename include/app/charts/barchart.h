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
    // P1-35：悬停读数 + 提交/候补/失败合计说明文字。
    void showBarTooltip(bool hovered, int index, QBarSet *barset);
    void refreshSummary(const QVector<int> &data);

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
