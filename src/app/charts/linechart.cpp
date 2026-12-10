#include <QFrame>
#include <QGraphicsLayout>
#include <QVBoxLayout>
#include "core/domain/literals.h"
#include <QLegendMarker>
#include "app/charts/linechart.h"


LineChartView::LineChartView(QWidget *parent) : QDialog(parent)
{
    // 让 QSS 的圆角描边生效（QWidget 子类默认不绘制样式表背景）。
    setAttribute(Qt::WA_StyledBackground, true);
    series = new QLineSeries;
    chart = new QChart;

    valueMax = 0;
    valueMaxIndex = 0;

    for (int i = 0; i < 9; i++) {
        data << QPointF(i, 0);
    }

    *series << data;
    chart->addSeries(series);

    chart->createDefaultAxes();
    // QChart 内部的 QGraphicsLayout 默认带 9px 内容边距，白色图表背景因此
    // 比 QChartView 小一圈，露出外层的灰色底，看起来像一圈边框。这里清零。
    chart->setBackgroundRoundness(0);
    if (chart->layout()) {
        chart->layout()->setContentsMargins(0, 0, 0, 0);
    }
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Horizontal);
    if (!absSeries.isEmpty()) {
        absSeries[0]->setRange(0, 8);
        absSeries[0]->setGridLineVisible(false);
        static_cast<QValueAxis *>(absSeries[0])->setLabelFormat("%u");
    }
    absSeries = chart->axes(Qt::Vertical);
    if (!absSeries.isEmpty()) {
        absSeries[0]->setRange(0, 100);
        absSeries[0]->setGridLineVisible(false);
        static_cast<QValueAxis *>(absSeries[0])->setLabelFormat("%u");
    }

    view = new QChartView(chart);
    view->setRenderHint(QPainter::Antialiasing);
    view->setFrameShape(QFrame::NoFrame);
    QVBoxLayout *vlayout = new QVBoxLayout;
    // 留 4px 让 QSS 的圆角描边不被 QChartView 盖住。
    vlayout->setContentsMargins(4, 4, 4, 4);
    vlayout->setSpacing(0);
    vlayout->addWidget(view);
    setLayout(vlayout);
    resize(600, 400);
}

LineChartView::~LineChartView()
{

}

void LineChartView::setTitle(const QString &title)
{
    chart->setTitle(title);
}

void LineChartView::setXSeriesTitle(const QString &title)
{
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Horizontal);
    if (!absSeries.isEmpty()) {
        absSeries[0]->setTitleText(title);
    }
}

void LineChartView::setYSeriesTitle(const QString &title)
{
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Vertical);
    if (!absSeries.isEmpty()) {
        absSeries[0]->setTitleText(title);
    }
}

void LineChartView::legendHide()
{
    chart->legend()->hide();
}

void LineChartView::update(int d)
{
    series->clear();
    for (int i = static_cast<int>(data.size() - 1); i > 0; i--) {
        data[i].setY(data[i - 1].y());
    }
    data[0].setY(d);
    *series << data;

    if (d > valueMax) {
        valueMax = d;
    } else {
        valueMaxIndex++;
        if (valueMaxIndex > data.size()) {
            valueMax = 0;
            valueMaxIndex = 0;
            for (int i = 0; i < data.size(); i++) {
                if (data[i].y() > valueMax) {
                    valueMax = static_cast<int>(data[i].y());
                    valueMaxIndex = i;
                }
            }
        }
    }
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Vertical);
    if (!absSeries.isEmpty()) {
        absSeries[0]->setRange(0, valueMax > 100 ? valueMax + 1 : 100);
    }
    //view->update();
}
