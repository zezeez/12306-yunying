#include <QFrame>
#include <QGraphicsLayout>
#include <QCursor>
#include <QLabel>
#include <QResizeEvent>
#include <QMargins>
#include <QToolTip>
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
    // 让坐标系铺满控件：QChart 默认四边各留 20px（margins），
    // 光清 layout 的 contentsMargins 不起作用，必须 setMargins(0)。
    // 剩下的间距来自坐标轴刻度标签本身，是读数必需的，不属于多余留白。
    chart->setBackgroundRoundness(0);
    chart->setMargins(QMargins(0, 0, 0, 0));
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
    // P1-34：悬停显示"时间 · N ms"。横轴每格 30 分钟，点 index 换算成
    // "N 分钟前"，避免旧实现的 0..8 无语义刻度。
    connect(series, &QLineSeries::hovered, this, &LineChartView::showPointTooltip);

    m_emptyLabel = new QLabel(_("暂无数据（每 30 分钟采样一次）"), view);
    m_emptyLabel->setObjectName(QStringLiteral("chartEmptyState"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_emptyLabel->setStyleSheet(QStringLiteral("color:#6B7280;background:transparent;"));

    QVBoxLayout *vlayout = new QVBoxLayout;
    // 留 4px 让 QSS 的圆角描边不被 QChartView 盖住。
    vlayout->setContentsMargins(4, 4, 4, 4);
    vlayout->setSpacing(0);
    vlayout->addWidget(view);
    setLayout(vlayout);
    setWindowTitle(_("时延统计"));
    resize(600, 400);
    refreshEmptyState();
}

void LineChartView::showPointTooltip(const QPointF &point, bool hovered)
{
    if (!hovered) {
        QToolTip::hideText();
        return;
    }
    const int minutesAgo = qMax(0, static_cast<int>(point.x())) * 30;
    QToolTip::showText(QCursor::pos(),
                       tr("%1 分钟前 · %2 ms").arg(minutesAgo).arg(point.y()),
                       view);
}

void LineChartView::refreshEmptyState()
{
    if (m_emptyLabel == nullptr) {
        return;
    }
    if (m_hasSample) {
        m_emptyLabel->hide();
    } else {
        m_emptyLabel->setGeometry(view->rect());
        m_emptyLabel->show();
        m_emptyLabel->raise();
    }
}

LineChartView::~LineChartView()
{

}

void LineChartView::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    if (m_emptyLabel != nullptr && m_emptyLabel->isVisible()) {
        m_emptyLabel->setGeometry(view->rect());
    }
}

void LineChartView::setTitle(const QString &title)
{
    chart->setTitle(title);
}

void LineChartView::setXSeriesTitle(const QString &title)
{
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Horizontal);
    if (!absSeries.isEmpty()) {
        // P1-34：横轴口径与刻度对齐——每格 30 分钟，明确写进标题。
        absSeries[0]->setTitleText(title + _("（每格 30 分钟）"));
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
    // P1-34：首个真实采样到达后收起空态覆盖层。
    if (!m_hasSample) {
        m_hasSample = true;
        refreshEmptyState();
    }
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
