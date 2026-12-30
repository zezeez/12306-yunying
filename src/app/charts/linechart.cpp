#include <QFrame>
#include <QGraphicsLayout>
#include <QCursor>
#include <QLabel>
#include <QResizeEvent>
#include <QMargins>
#include <QToolTip>
#include <QVBoxLayout>
#include <QKeyEvent>
#include <cmath>
#include "core/domain/literals.h"
#include <QLegendMarker>
#include "app/charts/linechart.h"
#include "app/services/theme.h"


LineChartView::LineChartView(QWidget *parent) : QDialog(parent)
{
    // 让 QSS 的圆角描边生效（QWidget 子类默认不绘制样式表背景）。
    setAttribute(Qt::WA_StyledBackground, true);
    series = new QLineSeries;
    // M30：QLineSeries 默认 pointsVisible=false，单个采样点画不出任何点；开启标记点保证单点可见。
    series->setPointsVisible(true);
    series->setMarkerSize(3);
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
        // M30：两侧各留半格，避免 x=0（最新采样）的标记点被左边界裁掉一半；
        // 左 0（最新）→ 右 8（旧）。刻度锚点固定在 0，负边界只作留白、不产生负刻度。
        //absSeries[0]->setRange(-0.5, 8.5);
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
        // I90：仅开 Y 轴水平网格，方便不悬停也能读数；颜色由 applyThemeColors 跟随主题设置。
        absSeries[0]->setGridLineVisible(true);
        static_cast<QValueAxis *>(absSeries[0])->setLabelFormat("%u");
    }

    view = new QChartView(chart);
    view->setRenderHint(QPainter::Antialiasing);
    view->setFrameShape(QFrame::NoFrame);
    // 修复图表残留像素点：QLineSeries 高频更新时默认 MinimalViewportUpdate 的脏矩形
    // 容易漏掉标记点/折线的抗锯齿边缘像素；时延图面积小，直接全视口重绘保证每次画干净。
    view->setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
    // 背景与文字颜色跟随主题：浅色 #FFFFFF（与 main.qss 一致），暗色 #1F2933（与 main-dark.qss
    // 容器底色一致），避免暗色下内层 QChart 仍是纯白底。切换主题经 Notifier 即时刷新。
    applyThemeColors(app::theme::currentDark());
    connect(&app::theme::Notifier::instance(), &app::theme::Notifier::darkChanged,
            this, &LineChartView::applyThemeColors);
    // P1-34：悬停显示"时间 · N ms"。横轴语义由 setBucketMode 指定：
    // Time30Min 时 index 换算成「N 分钟前」，PerSample 时换算成「第 N 次前」，
    // 避免旧实现的 0..8 无语义刻度。
    connect(series, &QLineSeries::hovered, this, &LineChartView::showPointTooltip);

    m_emptyLabel = new QLabel(view);
    m_emptyLabel->setObjectName(QStringLiteral("chartEmptyState"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    // 颜色与字号统一由 main.qss 的 QLabel#chartEmptyState 提供，不再写内联色值（M12）。

    m_summaryLabel = new QLabel(tr("暂无采样"));
    m_summaryLabel->setObjectName(QStringLiteral("chartSummary"));
    m_summaryLabel->setWordWrap(true);

    QVBoxLayout *vlayout = new QVBoxLayout;
    // 留 4px 让 QSS 的圆角描边不被 QChartView 盖住。
    vlayout->setContentsMargins(4, 4, 4, 4);
    vlayout->setSpacing(0);
    vlayout->addWidget(view);
    vlayout->addWidget(m_summaryLabel);
    setLayout(vlayout);
    // I90：图表提供无障碍名称与随采样刷新的文字摘要。

    refreshSummary();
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
    double spacing = point.x() - static_cast<int>(point.x());
    int scaleX = -1;
    if (spacing < 0.2)
        scaleX = static_cast<int>(point.x());
    else if (spacing > 0.8)
        scaleX = static_cast<int>(point.x()) + 1;

    if (scaleX >= 0 && scaleX < data.size()) {
        const QString when = m_bucketMode == BucketMode::Time30Min
                                 ? tr("%1分钟前").arg(scaleX * 30)
                                 : tr("t%1次采样").arg(scaleX);
        QToolTip::showText(QCursor::pos(),
                           tr("%1 · %2 ms").arg(when).arg(data[scaleX].y()),
                           view);
    }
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

void LineChartView::applyThemeColors(bool dark)
{
    if (chart == nullptr) {
        return;
    }
    const QColor bgColor(dark ? QStringLiteral("#1F2933") : QStringLiteral("#FFFFFF"));
    const QColor textColor(dark ? QStringLiteral("#C9D6E4") : QStringLiteral("#274B6D"));
    const QColor gridColor(dark ? QStringLiteral("#3A4552") : QStringLiteral("#E5E7EB"));
    chart->setBackgroundBrush(QBrush(bgColor));
    if (view != nullptr) {
        view->setBackgroundBrush(QBrush(bgColor));
    }
    chart->setTitleBrush(QBrush(textColor));
    if (chart->legend() != nullptr) {
        chart->legend()->setLabelColor(textColor);
    }
    const QList<QAbstractAxis *> hAxes = chart->axes(Qt::Horizontal);
    const QList<QAbstractAxis *> vAxes = chart->axes(Qt::Vertical);
    for (QAbstractAxis *axis : hAxes + vAxes) {
        if (axis != nullptr) {
            axis->setLabelsColor(textColor);
            axis->setTitleBrush(QBrush(textColor));
        }
    }
    if (!vAxes.isEmpty() && vAxes.first() != nullptr) {
        vAxes.first()->setGridLineColor(gridColor);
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

void LineChartView::setYSeriesTitle(const QString &title)
{
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Vertical);
    if (!absSeries.isEmpty()) {
        absSeries[0]->setTitleText(title);
    }
}

void LineChartView::setSeriesLabelFormat(enum Qt::Orientation orientation, const QString &format)
{
    QList<QAbstractAxis *> absSeries = chart->axes(orientation);
    if (!absSeries.isEmpty()) {
        auto *xAxis = qobject_cast<QValueAxis *>(absSeries[0]);
        xAxis->setLabelFormat(format);
    }
}

void LineChartView::refreshBucketLabels()
{
    // 横轴标题、空态提示与 tooltip 共用同一横轴口径，且与 setter 调用顺序无关。
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Horizontal);
    if (!absSeries.isEmpty()) {
        // 单位写进横轴标题；刻度只保留 5 个数字锚点（0/2/4/6/8），避免中文标签叠字。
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

void LineChartView::legendHide()
{
    chart->legend()->hide();
}

int LineChartView::averageDelayMs() const
{
    double sum = 0.0;
    int count = 0;
    for (const QPointF &point : data) {
        if (point.y() < 0) {
            continue;
        }
        sum += point.y();
        ++count;
    }
    return count == 0 ? -1 : qRound(sum / count);
}

void LineChartView::refreshSummary()
{
    if (m_summaryLabel == nullptr) {
        return;
    }
    QString description;
    int count = 0;
    int maxVal = 0;
    int latest = 0;
    for (const QPointF &point : data) {
        if (point.y() < 0) {
            continue;
        }
        const int v = static_cast<int>(point.y());
        if (count == 0) {
            latest = v;  // data[0] 始终是最新采样
        }
        maxVal = qMax(maxVal, v);
        ++count;
    }
    description = count == 0
        ? tr("暂无采样")
        : tr("最新 %1 ms · 均值 %2 ms · 最高 %3 ms（共 %4 个采样）")
              .arg(latest)
              .arg(averageDelayMs())
              .arg(maxVal)
              .arg(count);
    m_summaryLabel->setText(description);
    setAccessibleDescription(description);
    if (view != nullptr) {
        view->setAccessibleDescription(description);
    }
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
    // 用 replace 原地替换点列表，避免每次 clear+追加 反复销毁/新建标记点图形项产生残点。
    QVector<QPointF> sampled;
    for (const QPointF &point : data) {
        if (point.y() >= 0) {
            sampled.append(point);
        }
    }
    series->replace(sampled);

    valueMax = 0;
    for (const QPointF &point : sampled) {
        if (point.y() > valueMax) {
            valueMax = static_cast<int>(point.y());
        }
    }
    QList<QAbstractAxis *> absSeries = chart->axes(Qt::Vertical);
    if (!absSeries.isEmpty()) {
        // I91：窗口内最大值定标，向上留 15% 并按 20ms 取整，避免最高点被裁；
        // 不用分位数截断——它会把最坏时延藏起来，只在稀疏手工查询时短暂放大毛刺。
        const int top = qMax(100, static_cast<int>(std::ceil(valueMax * 1.15 / 20.0) * 20));
        absSeries[0]->setRange(0, top);
    }
    refreshSummary();
    //view->update();
}
