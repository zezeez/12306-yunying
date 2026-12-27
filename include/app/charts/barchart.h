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
    // L65：横轴显示短标签，摘要/悬停仍用完整“N 小时前”文案。
    QString hourBucketFullText(int index) const;
    // 按当前明暗主题同步图表背景、网格、轴文字、标题与图例颜色。
    void applyThemeColors(bool dark);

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
