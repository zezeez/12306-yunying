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
    // 横轴语义：同一视图有两条不同节拍的数据源。
    //   Time30Min：每 30 分钟一个均值桶（NetMetrics::delayUpdated，9 桶 = 4 小时）；
    //   PerSample：每格一次 12306 请求 RTT 样本（NetMetrics::networkQualityUpdated）。
    enum class BucketMode { Time30Min, PerSample };

    LineChartView(QWidget *parent = nullptr);
    ~LineChartView();
    void setTitle(const QString &title);
    void setSeriesLabelFormat(enum Qt::Orientation orientation, const QString &format);
    void setBucketMode(BucketMode mode);
    void setXSeriesTitle(const QString &title);
    void setYSeriesTitle(const QString &title);
    void legendHide();
    void update(int d);

public slots:
    // 内嵌进日志 dock 时图表是子控件（!isWindow()），Esc 不得走 QDialog::reject() 隐藏图表。
    void reject() override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    // 图表自身摘要用的已采样桶均值（ms）；尚无采样返回 -1。
    // 仅表达时间段维度的展示数据，不供定时抢票首查 RTT 使用。
    int averageDelayMs() const;
    // 悬停读数 tooltip + 首个采样前的空态提示。
    void showPointTooltip(const QPointF &point, bool hovered);
    void refreshEmptyState();
    void refreshBucketLabels();
    // 图表下方常驻“最新/均值/最高”摘要，悬停不再是唯一读数。
    void refreshSummary();
    // 按当前明暗主题同步图表背景、网格、轴文字与标题颜色（订阅 darkChanged 即时刷新）。
    void applyThemeColors(bool dark);

    QLineSeries *series;
    QChart *chart;
    QChartView *view;
    QValueAxis *axisX;
    QValueAxis *axisY;
    QVector<QPointF> data;
    QLabel *m_emptyLabel = nullptr;
    QLabel *m_summaryLabel = nullptr;
    bool m_hasSample = false;
    BucketMode m_bucketMode = BucketMode::Time30Min;
    QString m_xTitle;
    int valueMax;
    int valueMaxIndex;
};

#endif // LINECHART_H
