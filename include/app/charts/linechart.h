#ifndef LINECHART_H
#define LINECHART_H
#include <QLineSeries>
#include <QChart>
#include <QChartView>
#include <QDialog>
#include <QValueAxis>

class QLabel;

class LineChartView : public QDialog
{
    Q_OBJECT
public:
    LineChartView(QWidget *parent = nullptr);
    ~LineChartView();
    void setTitle(const QString &title);
    void setXSeriesTitle(const QString &title);
    void setYSeriesTitle(const QString &title);
    void legendHide();
    void update(int d);
protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    // P1-34：悬停读数 tooltip + 首个采样前的空态提示。
    void showPointTooltip(const QPointF &point, bool hovered);
    void refreshEmptyState();

    QLineSeries *series;
    QChart *chart;
    QChartView *view;
    QValueAxis *axisX;
    QValueAxis *axisY;
    QVector<QPointF> data;
    QLabel *m_emptyLabel = nullptr;
    bool m_hasSample = false;
    int valueMax;
    int valueMaxIndex;
};

#endif // LINECHART_H
