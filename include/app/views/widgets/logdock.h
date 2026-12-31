#ifndef APP_UI_WIDGET_LOGDOCK_H
#define APP_UI_WIDGET_LOGDOCK_H

#include <QColor>
#include <QDateTime>
#include <QTextEdit>
#include <QWidget>
#include <deque>
#include <functional>
#include <utility>

namespace core { class LogBus; }

class QComboBox;
class QDialog;
class QEvent;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTimer;
class LineChartView;

// 日志区：运行日志、历史提交、时延曲线。
// 只负责「把文本显示出来」，不知道购票/候补流程，也不反向依赖主窗口；
// 是否需要同时写入历史记录由外部注入的谓词决定。
// 两个日志视图都用 QPlainTextEdit：日志是纯文本，且它的 maximumBlockCount
// 淘汰只重排变更块；QTextBrowser 会从文档头部重走整篇富文本布局。
class LogDock : public QWidget
{
    Q_OBJECT

public:
    explicit LogDock(QWidget *parent = nullptr);
    // 默认尺寸偏好：拉高日志区默认高度（不影响最小高度，用户仍可自由拖小）。
    QSize sizeHint() const override;

    // 带时间戳追加一条运行日志（时间戳取当前时刻；用于 UI 线程同步调用）。
    void appendLog(const QString &text, int level = 0);
    // 带颜色追加（用于需要强调的提示）。
    void appendColorLog(const QString &text, const QColor &color, int level = 0);

    void updateLatency(int d);
    void showHistoryDialog();
    void clearLog();
    // toast "查看日志"动作：打开后自动切到错误过滤。
    void focusErrorLogs();

    // 直接订阅日志总线（网络层与时间同步都往它里面 post），主窗口不再中转。
    void wireLogBus(core::LogBus *bus);

    // 抢票/候补流程运行期间，日志同时留一份到「历史提交」。
    void setFlowBusyChecker(std::function<bool()> checker);

    // 诊断用：在总线日志末尾显示「生产→显示」的排队延迟（默认关闭）。
    // 打开后日志形如 "...消息 (+123ms)"，用于核对事件队列是否积压；核对完关掉即可。
    void setShowQueueLag(bool show);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    // 总线消息携带生产端时间戳与级别，显示时不得改用当前时刻或按文案猜级别。
    void onBusMessage(const QDateTime &timestamp, const QString &text, int level);
    // 全部/只看错误/只看抢票 + 关键字搜索，重放已缓存的日志行。
    void applyLogFilter();
    // #3：搜索框输入防抖到期后才重放日志（150–250ms）。
    void onSearchDebounced();

private:
    struct LogEntry {
        QString line;
        QColor color;
        int level = 0;
    };
    // 无效颜色表示普通日志：不写字符格式，跟随 QPlainTextEdit 的主题色。
    void recordLine(const QString &line, const QColor &color = QColor(), int level = 0);
    bool lineMatchesFilter(const QString &line, int level) const;
    // P1-36：过滤后刷新"显示 N / 5000"计数与"没有匹配"占位。
    void refreshFilterFeedback();
    // #3：缓存当前筛选类别与规范化关键字，避免每行重复 tr()/trimmed()。
    void refreshFilterState();

    QPlainTextEdit *m_browser = nullptr;
    QPlainTextEdit *m_historyBrowser = nullptr;
    QDialog *m_historyDialog = nullptr;
    LineChartView *m_latencyChart = nullptr;
    QComboBox *m_filterCb = nullptr;
    QLineEdit *m_searchLe = nullptr;
    QLabel *m_countLabel = nullptr;    // P1-36：显示 N / 5000 条
    QLabel *m_filterEmptyLabel = nullptr;  // L58：零命中覆盖层（不进文档，不污染复制）
    QTimer *m_searchDebounce = nullptr;
    // T9：满 5000 块头部淘汰时，逐行全量重扫改为去抖一次；记录上次已应用的选区避免无谓重绘。
    QTimer *m_highlightDebounce = nullptr;
    QTimer *m_historyTitleTimer = nullptr;
    QPushButton *m_historyExportPb = nullptr;
    bool m_highlightDirty = false;
    QList<QTextEdit::ExtraSelection> m_appliedSelections;
    // T10：过滤状态未变时跳过整表重放。
    bool m_filterAppliedOnce = false;
    QString m_appliedFilterMode;
    QString m_appliedFilterKeyword;
    void refreshHistoryDialogTitle();
    // L58：参照 LineChartView::refreshEmptyState 的过滤零命中覆盖层定位与显隐。
    void positionFilterEmptyLabel();
    void exportTextToFile(const QString &defaultName, const QString &content, QWidget *parentWidget);
    // I83：搜索命中用 ExtraSelection 高亮，不改写行文本/字符格式。
    void applySearchHighlights(bool fullScan);
    // 追加行时只安排一次合并扫描，避免每行对全部选区 setExtraSelections（O(n²)）。
    void scheduleSearchHighlight();
    void scheduleHistoryTitleRefresh();
    QList<QTextEdit::ExtraSelection> m_extraSelections;
    int m_highlightedPos = 0;

    // #3：缓存的筛选状态（refreshFilterState 更新）。
    QString m_filterMode;
    QString m_filterKeyword;
    QString m_grabWords[2];
    // 原始日志行、颜色与级别：过滤时按这份缓存重放，不丢失历史。
    // 无效颜色是普通日志的标记，重放时继续跟随主题色。
    // 用 deque：超过上限时从头弹出行是 O(1)，QVector::remove(0, n) 要搬移整段。
    std::deque<LogEntry> m_logEntries;
    int m_shownCount = 0;   // 当前筛选命中数（由增删行增量维护，不数文档块）
    // #3：历史窗口隐藏期间只累积行，打开时一次性渲染，避免后台逐行排版。
    std::deque<std::pair<QString, QColor>> m_pendingHistory;
    std::function<bool()> m_isFlowBusy;
    bool m_showQueueLag = false;
};

#endif // APP_UI_WIDGET_LOGDOCK_H
