#include "app/charts/barchart.h"
#include "core/domain/literals.h"
#include <QFrame>
#include <QGraphicsLayout>
#include <QMargins>
#include <QVBoxLayout>


BarChartView::BarChartView(QWidget *parent) : QDialog(parent)
{
    // 让 QSS 的圆角描边生效（QWidget 子类默认不绘制样式表背景）。
    setAttribute(Qt::WA_StyledBackground, true);
    QStringList desc = {
        _("提交"),
        _("失败提交"),
        _("候补"),
        _("失败候补"),
        _("网络异常"),
        _("错误应答"),
    };
    valueMax = 0;
    valueMaxIndex = 0;

    dataSet.resize(desc.size());
    series = new QBarSeries;
    for (int i = 0; i < dataSet.size(); i++) {
        dataSet[i] = new QBarSet(desc[i]);
        series->append(dataSet[i]);
    }
    chart = new QChart;
    chart->addSeries(series);
    chart->setTitle(_("异常统计"));
    chart->setAnimationOptions(QChart::SeriesAnimations);
    // 让坐标系铺满控件：QChart 默认四边各留 20px（margins），
    // 光清 layout 的 contentsMargins 不起作用，必须 setMargins(0)。
    // 剩下的间距来自坐标轴刻度文字与图例，是读数必需的占位。
    chart->setBackgroundRoundness(0);
    chart->setMargins(QMargins(0, 0, 0, 0));
    if (chart->layout()) {
        chart->layout()->setContentsMargins(0, 0, 0, 0);
    }

    QStringList hours = {
        _("1"),
        _("2"),
        _("3"),
        _("4"),
        _("5"),
        _("6"),
        _("7"),
        _("8"),
        _("9"),
        _("10"),
        _("11"),
        _("12"),
    };
    for (int i = 0; i < dataSet.size(); i++) {
        for (int j = 0; j < hours.size(); j++) {
            *dataSet[i] << 0;
        }
    }
    axisX = new QBarCategoryAxis;
    axisX->append(hours);
    axisX->setTitleText(_("过去/小时"));
    axisX->setGridLineVisible(false);
    chart->addAxis(axisX, Qt::AlignBottom);
    series->attachAxis(axisX);

    axisY = new QValueAxis;
    axisY->setRange(0, 30);
    axisY->setLabelFormat(_("%d"));
    axisY->setTitleText(_("次数"));
    axisY->setGridLineVisible(false);
    chart->addAxis(axisY, Qt::AlignLeft);
    series->attachAxis(axisY);

    chart->legend()->setVisible(true);
    chart->legend()->setAlignment(Qt::AlignBottom);

    view = new QChartView(chart);
    view->setRenderHint(QPainter::Antialiasing);
    // QChartView 默认无边框；外层布局边距也归零，让图表铺满控件。
    view->setFrameShape(QFrame::NoFrame);
    QVBoxLayout *vlayout = new QVBoxLayout;
    // 留 4px 让 QSS 的圆角描边不被 QChartView 盖住。
    vlayout->setContentsMargins(4, 4, 4, 4);
    vlayout->setSpacing(0);
    vlayout->addWidget(view);
    setLayout(vlayout);
    resize(600, 400);
}

BarChartView::~BarChartView()
{

}

void BarChartView::update(QVector<int> &d)
{
    QStringList desc = {
        _("提交"),
        _("失败提交"),
        _("候补"),
        _("失败候补"),
        _("网络异常"),
        _("错误应答"),
    };
    if (d.size() < desc.size()) {
        return;
    }

    bool setMax = false;
    for (int i = 0; i < desc.size(); i++) {
        dataSet[i]->remove(11);
        dataSet[i]->insert(0, d[i]);
        if (d[i] > valueMax) {
            valueMax = d[i];
            valueMaxIndex = 0;
            setMax = true;
        }
    }
    if (!setMax) {
        valueMaxIndex++;
        if (valueMaxIndex > 11) {
            valueMax = 0;
            valueMaxIndex = 0;
            for (int i = 0; i < desc.size(); i++) {
                for (int j = 0; j < 12; j++) {
                    if (dataSet[i]->at(j) > valueMax) {
                        valueMax = static_cast<int>(dataSet[i]->at(j));
                        valueMaxIndex = j;
                    }
                }
            }
        }
    }
    axisY->setRange(0, valueMax > 10 ? valueMax + 1 : 10);
    //view->update();
}
