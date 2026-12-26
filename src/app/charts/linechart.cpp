#include <QFrame>
#include <QGraphicsLayout>
#include <QCursor>
#include <QLabel>
#include <QResizeEvent>
#include <QMargins>
#include <QToolTip>
#include <QVBoxLayout>
#include <QKeyEvent>
#include "core/domain/literals.h"
#include <QLegendMarker>
#include "app/charts/linechart.h"


LineChartView::LineChartView(QWidget *parent) : QDialog(parent)
{
    // 让 QSS 的圆角描边生效（QWidget 子类默认不绘制样式表背景）。
    setAttribute(Qt::WA_StyledBackground, true);
    series = new QLineSeries;
    // M30：QLineSeries 默认 pointsVisible=false，单个采样点画不出任何点；开启标记点保证单点可见。
    series->setPointsVisible(true);
    series->setMarkerSize(5);
    chart = new QChart;

    valueMax = 0;
    valueMaxIndex = 0;

    // -1 表示尚未采样：未采样槽不绘成 0 ms，避免看起来像"掉线"。
    for (int i = 0; i < 9; i++) {
        data << QPointF(i, -1);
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
        // M30：两侧各留半格，避免 x=0（最新采样）的标记点被左边界裁掉一半。
        // 刻度锚点固定在 0，负边界只作留白、不产生负刻度。
        absSeries[0]->setRange(-0.5, 8.5);
        auto *xAxis = qobject_cast<QValueAxis *>(absSeries[0]);
        if (xAxis != nullptr) {
            xAxis->setTickAnchor(0);
            xAxis->setTickInterval(2);
        }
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
    // P1-34：悬停显示"时间 · N ms"。横轴语义由 setBucketMode 指定：
    // Time30Min 时 index 换算成「N 分钟前」，PerSample 时换算成「第 N 次前」，
    // 避免旧实现的 0..8 无语义刻度。
    connect(series, &QLineSeries::hovered, this, &LineChartView::showPointTooltip);

    m_emptyLabel = new QLabel(view);
    m_emptyLabel->setObjectName(QStringLiteral("chartEmptyState"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    // 颜色与字号统一由 main.qss 的 QLabel#chartEmptyState 提供，不再写内联色值（M12）。

    QVBoxLayout *vlayout = new QVBoxLayout;
    // 留 4px 让 QSS 的圆角描边不被 QChartView 盖住。
    vlayout->setContentsMargins(4, 4, 4, 4);
    vlayout->setSpacing(0);
    vlayout->addWidget(view);
    setLayout(vlayout);
    setWindowTitle(_("时延统计"));
    resize(600, 400);
    refreshBucketLabels();
    refreshEmptyState();
    // L66：单序列时延图不显示未命名空图例（内嵌与独立对话框统一在构造末尾隐藏，
    // 不能只在 LogDock 内嵌处 legendHide，也不能只 setName 改文字）。
    chart->legend()->hide();
}

void LineChartView::showPointTooltip(const QPointF &point, bool hovered)
{
    if (!hovered) {
        QToolTip::hideText();
        return;
    }
    const int index = qMax(0, static_cast<int>(point.x()));
    const QString when = m_bucketMode == BucketMode::Time30Min
        ? tr("%1 分钟前").arg(index * 30)
        : (index == 0 ? tr("最新") : tr("第 %1 次前").arg(index));
    QToolTip::showText(QCursor::pos(),
                       tr("%1 · %2 ms").arg(when).arg(point.y()),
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

void LineChartView::reject()
{
    if (!isWindow()) {
        return;
    }
    QDialog::reject();
}

void LineChartView::keyPressEvent(QKeyEvent *event)
{
    if (!isWindow() && event != nullptr && event->key() == Qt::Key_Escape) {
        // 内嵌在日志区里不是顶层弹窗：吞掉 Esc（accept 阻止继续冒泡到父窗口），
        // 同时 reject() 兜底拦截任何走 QDialog::reject() 的关闭路径。
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void LineChartView::setTitle(const QString &title)
{
    chart->setTitle(title);
}

void LineChartView::setBucketMode(BucketMode mode)
{
    m_bucketMode = mode;
    refreshBucketLabels();
}

void LineChartView::setXSeriesTitle(const QString &title)
{
    m_xTitle = title;
    refreshBucketLabels();
}

void LineChartView::refreshBucketLabels()
{
    // 横轴标题、空态提示与 tooltip 共用同一横轴口径，且与 setter 调用顺序无关。
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Horizontal);
    if (!absSeries.isEmpty()) {
        const QString suffix = m_bucketMode == BucketMode::Time30Min
            ? _("（每格 30 分钟）") : QString();
        absSeries[0]->setTitleText(m_xTitle + suffix);
    }
    if (m_emptyLabel != nullptr) {
        m_emptyLabel->setText(
            m_bucketMode == BucketMode::Time30Min
                ? _("暂无数据（每 30 分钟采样一次，单位 ms）")
                : _("暂无数据（每次 12306 请求记录一次，单位 ms）"));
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
    for (int i = static_cast<int>(data.size() - 1); i > 0; i--) {
        data[i].setY(data[i - 1].y());
    }
    data[0].setY(d);
    // 只绘制真实采样点，未采样槽保持断线而非 0 ms。
    series->clear();
    QVector<QPointF> sampled;
    for (const QPointF &point : data) {
        if (point.y() >= 0) {
            sampled.append(point);
        }
    }
    *series << sampled;

    valueMax = 0;
    for (const QPointF &point : sampled) {
        if (point.y() > valueMax) {
            valueMax = static_cast<int>(point.y());
        }
    }
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Vertical);
    if (!absSeries.isEmpty()) {
        // 顶部多留一点余量，避免最高点的标记圆被裁切。
        absSeries[0]->setRange(0, valueMax > 100 ? valueMax + 5 : 100);
    }
    //view->update();
}
