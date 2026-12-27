#include "app/charts/barchart.h"
#include "core/domain/literals.h"
#include "app/services/theme.h"
#include <QCursor>
#include <QFrame>
#include <QGraphicsLayout>
#include <QLabel>
#include <QMargins>
#include <QToolTip>
#include <QVBoxLayout>
#include <cmath>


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

    // L65：窄窗下“1 小时前”等长标签会被 Qt 截断成歧义的“1...”。
    // 横轴刻度改短标签“现在 / 1h…11h”，由横轴标题“小时前”承载单位，
    // 并设最小尺寸避免继续拖窄；摘要与悬停仍用完整时段文案（hourBucketFullText）。
    QStringList hours;
    hours << _("现在");
    for (int i = 1; i < 12; ++i) {
        hours << QStringLiteral("%1h").arg(i);
    }
    for (int i = 0; i < dataSet.size(); i++) {
        for (int j = 0; j < hours.size(); j++) {
            *dataSet[i] << 0;
        }
    }
    axisX = new QBarCategoryAxis;
    axisX->append(hours);
    axisX->setTitleText(_("小时前"));
    axisX->setGridLineVisible(false);
    chart->addAxis(axisX, Qt::AlignBottom);
    series->attachAxis(axisX);

    axisY = new QValueAxis;
    axisY->setRange(0, 30);
    axisY->setLabelFormat(_("%d"));
    axisY->setTitleText(_("次数（窗口内最大值定标）"));
    // I90：仅开 Y 轴水平网格；背景、网格与文字颜色由 applyThemeColors 统一按主题设置。
    axisY->setGridLineVisible(true);
    chart->addAxis(axisY, Qt::AlignLeft);
    series->attachAxis(axisY);

    chart->legend()->setVisible(true);
    chart->legend()->setAlignment(Qt::AlignBottom);

    // P1-35：悬停显示"序列：N 次"。
    connect(series, &QBarSeries::hovered, this, &BarChartView::showBarTooltip);

    // P1-35：提交/候补是总量，与失败计数共用纵轴会压扁异常柱；
    // 柱形只表达各序列绝对值，说明文字按时间段逐行给出读数（M29）。
    m_summaryLabel = new QLabel(_("暂无记录"));
    m_summaryLabel->setObjectName(QStringLiteral("chartSummary"));
    m_summaryLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);

    view = new QChartView(chart);
    view->setRenderHint(QPainter::Antialiasing);
    // QChartView 默认无边框；外层布局边距也归零，让图表铺满控件。
    view->setFrameShape(QFrame::NoFrame);
    applyThemeColors(app::theme::currentDark());
    connect(&app::theme::Notifier::instance(), &app::theme::Notifier::darkChanged,
            this, &BarChartView::applyThemeColors);
    QVBoxLayout *vlayout = new QVBoxLayout;
    // 留 4px 让 QSS 的圆角描边不被 QChartView 盖住。
    vlayout->setContentsMargins(4, 4, 4, 4);
    vlayout->setSpacing(0);
    vlayout->addWidget(view);
    vlayout->addWidget(m_summaryLabel);
    setLayout(vlayout);
    setAccessibleName(_("异常统计柱状图"));
    view->setAccessibleName(_("异常统计柱状图"));
    refreshSummary();
    setWindowTitle(_("异常统计"));
    setMinimumSize(720, 420);
    resize(720, 420);
}

QString BarChartView::hourBucketFullText(int index) const
{
    return index <= 0 ? tr("现在") : tr("%1 小时前").arg(index);
}

void BarChartView::showBarTooltip(bool hovered, int index, QBarSet *barset)
{
    if (!hovered || barset == nullptr || index < 0 || index >= barset->count()) {
        QToolTip::hideText();
        return;
    }
    const QString hour = hourBucketFullText(index);
    QToolTip::showText(QCursor::pos(),
                       tr("%1 · %2：%3 次")
                           .arg(hour, barset->label())
                           .arg(static_cast<int>(barset->at(index))),
                       view);
}

void BarChartView::refreshSummary()
{
    if (m_summaryLabel == nullptr || dataSet.size() < 6) {
        return;
    }
    // M29：不做跨桶合计，每个时间段单独显示——
    // 一行一个时段（提交/候补/失败合计），按“现在”→“N 小时前”排列；
    const QStringList hours = axisX != nullptr ? axisX->categories() : QStringList();
    QStringList lines;
    const int buckets = qMin(hours.size(), dataSet[0]->count());
    for (int j = 0; j < buckets; ++j) {
        // 序列顺序：提交/失败提交/候补/失败候补/网络异常/错误应答。
        const int submitted = static_cast<int>(dataSet[0]->at(j));
        const int pending = static_cast<int>(dataSet[2]->at(j));
        const int failures = static_cast<int>(dataSet[1]->at(j))
                             + static_cast<int>(dataSet[3]->at(j))
                             + static_cast<int>(dataSet[4]->at(j))
                             + static_cast<int>(dataSet[5]->at(j));
        if (submitted + pending + failures > 0) {
            lines << tr("%1：提交 %2 次、候补 %3 次、失败合计 %4 次")
                         .arg(j < hours.size() ? hourBucketFullText(j) : QString::number(j))
                         .arg(submitted)
                         .arg(pending)
                         .arg(failures);
        }
    }
    const QString summary = lines.isEmpty() ? tr("暂无记录") : lines.join(QLatin1Char('\n'));
    m_summaryLabel->setText(summary);
    // I90：无障碍摘要随每次刷新同步。
    setAccessibleDescription(summary);
    if (view != nullptr) {
        view->setAccessibleDescription(summary);
    }
}

void BarChartView::applyThemeColors(bool dark)
{
    if (chart == nullptr) {
        return;
    }
    // 暗色背景与 main-dark.qss 的 BarChartView 容器底色（#1F2933）一致，避免 Qt Charts 默认白底。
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
    for (QAbstractAxis *axis : {static_cast<QAbstractAxis *>(axisX), static_cast<QAbstractAxis *>(axisY)}) {
        if (axis != nullptr) {
            axis->setLabelsColor(textColor);
            axis->setTitleBrush(QBrush(textColor));
        }
    }
    if (axisY != nullptr) {
        axisY->setGridLineColor(gridColor);
    }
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
    // I91：窗口内最大值定标，向上留 15% 并按 10 取整。
    const int top = qMax(10, static_cast<int>(std::ceil(valueMax * 1.15 / 10.0) * 10));
    axisY->setRange(0, top);
    refreshSummary();
    //view->update();
}
