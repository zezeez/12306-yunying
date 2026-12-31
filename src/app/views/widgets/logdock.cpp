#include "app/views/widgets/logdock.h"
#include "app/services/layout_metrics.h"

#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QKeySequence>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QSaveFile>
#include <QFutureWatcher>
#include <QPointer>
#include <QtConcurrent>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

#include "app/charts/linechart.h"
#include "app/services/theme.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

namespace {

// 全栏统一的时间戳格式（带毫秒），彩色日志与总线日志都用同一套，方便对比间隔。
QString stampedLine(const QDateTime &timestamp, const QString &text)
{
    return timestamp.toString(_("yyyy-MM-dd hh:mm:ss.zzz"))
        + QStringLiteral(" ") + text;
}

// I83：等宽字体栈 + 不折行（横向滚动），时间戳与列对齐便于阅读长回包。
void configureLogFont(QPlainTextEdit *edit)
{
    if (edit == nullptr) {
        return;
    }
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"),
                      QStringLiteral("SF Mono"), QStringLiteral("Menlo"),
                      QStringLiteral("DejaVu Sans Mono"), QStringLiteral("monospace")});
    font.setPointSizeF(9.5);
    edit->setFont(font);
    edit->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
}

// I83：错误级行用语义色区分，不依赖用户逐行猜级别；显式彩色日志仍优先。
QColor effectiveLogColor(const QColor &color, int level)
{
    if (color.isValid()) {
        return color;
    }
    // 错误行颜色跟随主题角色表（暗色下自动换用高对比亮红）。
    return level >= core::LogBus::LevelError
        ? app::theme::color(app::theme::ColorRole::LogError)
        : QColor();
}

// 日志一律按纯文本插入。普通日志不设置前景色，继承 QPlainTextEdit 的
// main.qss 主题色；只有强调日志才写入 QTextCharFormat 的颜色。
// QPlainTextEdit 不做富文本解析，服务端回包里的 <a> 等标签不会再影响日志栏样式。
// 淘汰交给 QPlainTextEdit::setMaximumBlockCount：它只重排变更块，不像
// QTextBrowser 那样从文档头部重走整篇布局（5000 行上限下约 3.8ms/行）。
// 自动滚动只在追加前已经停在底部时发生，用户向上翻看时不会被强行拉回。
void appendLogLine(QPlainTextEdit *edit, const QString &line, const QColor &color)
{
    if (edit == nullptr) {
        return;
    }
    QScrollBar *scrollBar = edit->verticalScrollBar();
    // 历史窗口隐藏时滚动条可能停在 0，打开后应当直接看到最新行。
    const bool followTail = !edit->isVisible() || scrollBar == nullptr
                            || scrollBar->value() >= scrollBar->maximum() - 2;

    QTextCursor cursor(edit->document());
    cursor.movePosition(QTextCursor::End);
    if (!edit->document()->isEmpty()) {
        cursor.insertBlock();
    }
    QTextCharFormat format;
    // 无效颜色表示“跟随主题”，这时不写 foreground，让 QSS 的 color 生效。
    if (color.isValid()) {
        format.setForeground(QBrush(color));
    }
    cursor.insertText(line, format);

    if (followTail) {
        edit->setTextCursor(cursor);
        edit->ensureCursorVisible();
    }
}

// #3：过滤重放用单个游标批量插入，末尾只滚动一次。每行新建 QTextCursor/
// QTextCharFormat 并逐行 ensureCursorVisible 在 5000 行时开销明显。
// L48：只看错误按 LogBus 结构化级别过滤（level >= LevelError），不再猜中文词。
template <typename EntryT>
void appendLogLinesBatch(QPlainTextEdit *edit,
                         const std::deque<EntryT> &entries,
                         const QString &mode, const QString &keyword,
                         const QString (&grabWords)[2],
                         int *shownCount = nullptr)
{
    if (edit == nullptr) {
        return;
    }
    QScrollBar *scrollBar = edit->verticalScrollBar();
    const bool followTail = !edit->isVisible() || scrollBar == nullptr
                            || scrollBar->value() >= scrollBar->maximum() - 2;

    QTextCursor cursor(edit->document());
    cursor.movePosition(QTextCursor::End);
    // T10：整批插入包在单个 edit block 里，避免 5000 次逐行文档变更/滚动条重算。
    cursor.beginEditBlock();
    QTextCharFormat colorFormat;
    bool first = true;
    for (const auto &entry : entries) {
        const QString &line = entry.line;
        bool matches = true;
        if (mode == QStringLiteral("error")) {
            matches = entry.level >= core::LogBus::LevelError;
        } else if (mode == QStringLiteral("grab")) {
            matches = line.contains(grabWords[0]) || line.contains(grabWords[1]);
        }
        if (matches && !keyword.isEmpty()) {
            matches = line.contains(keyword, Qt::CaseInsensitive);
        }
        if (!matches) {
            continue;
        }
        if (shownCount != nullptr) {
            ++(*shownCount);
        }
        if (!first) {
            cursor.insertBlock();
        }
        first = false;
        const QColor color = effectiveLogColor(entry.color, entry.level);
        if (color.isValid()) {
            colorFormat.setForeground(QBrush(color));
            cursor.insertText(line, colorFormat);
        } else {
            // 无效颜色：跟随主题色，不设置 foreground。
            cursor.insertText(line);
        }
    }
    cursor.endEditBlock();
    if (followTail) {
        edit->setTextCursor(cursor);
        edit->ensureCursorVisible();
    }
}

} // namespace

LogDock::LogDock(QWidget *parent)
    : QWidget(parent)
{
    m_browser = new QPlainTextEdit;
    m_browser->setObjectName(QStringLiteral("logBrowser"));
    m_browser->setReadOnly(true);
    m_browser->setPlaceholderText(tr("暂无运行日志"));
    m_browser->document()->setMaximumBlockCount(5000);  // 长时间挂机时限制日志行数
    configureLogFont(m_browser);

    // L58：参照 LineChartView 的 m_emptyLabel，过滤零命中提示用透明点击穿透的覆盖层，
    // 不写进文档（避免“显示 1 / N 条”假象和复制污染）。颜色走 QSS #logFilterEmptyHint。
    m_filterEmptyLabel = new QLabel(m_browser->viewport());
    m_filterEmptyLabel->setObjectName(QStringLiteral("logFilterEmptyHint"));
    m_filterEmptyLabel->setAlignment(Qt::AlignCenter);
    m_filterEmptyLabel->setWordWrap(true);
    m_filterEmptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_filterEmptyLabel->hide();
    m_browser->viewport()->installEventFilter(this);

    m_latencyChart = new LineChartView;
    // M7：LineChartView 继承 QDialog（默认带 Qt::Window 标志），直接塞进布局仍是窗口类型，
    // isWindow() 仍为 true。内嵌到日志区必须显式改为 Qt::Widget 子控件，Esc/reject 才不会隐藏它。
    m_latencyChart->setWindowFlags(Qt::Widget);
    // 日志面板内嵌图由 networkQualityUpdated 逐请求驱动，不是 30 分钟均值桶。
    m_latencyChart->setBucketMode(LineChartView::BucketMode::PerSample);
    m_latencyChart->legendHide();
    m_latencyChart->setTitle(tr("实时请求时延"));
    m_latencyChart->setYSeriesTitle(tr("ms"));
    m_latencyChart->setSeriesLabelFormat(Qt::Horizontal, QStringLiteral("t%u"));
    m_latencyChart->setAccessibleName(_("实时请求时延统计折线图"));

    QHBoxLayout *contentRow = new QHBoxLayout;
    contentRow->setSpacing(0);
    contentRow->addWidget(m_browser);
    contentRow->addWidget(m_latencyChart);

    // 日志区自己拥有完整工具条：过滤、搜索、清空、历史提交。
    // QDockWidget 只负责标题和停靠，不再外包一层容器，widget() 就是 LogDock。
    QHBoxLayout *toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(8, 4, 8, 4);
    toolbar->setSpacing(8);

    m_filterCb = new QComboBox;
    m_filterCb->addItem(tr("全部"), QStringLiteral("all"));
    m_filterCb->addItem(tr("只看错误"), QStringLiteral("error"));
    m_filterCb->addItem(tr("只看抢票"), QStringLiteral("grab"));
    m_filterCb->setToolTip(tr("日志级别过滤"));
    m_filterCb->setAccessibleName(tr("日志过滤"));
    m_searchLe = new QLineEdit;
    m_searchLe->setPlaceholderText(tr("搜索日志（Ctrl+L）"));
    m_searchLe->setToolTip(tr("按关键字过滤日志"));
    m_searchLe->setAccessibleName(tr("搜索日志"));
    // P1-36：一键清除搜索关键字。
    m_searchLe->setClearButtonEnabled(true);
    toolbar->addWidget(m_filterCb);
    toolbar->addWidget(m_searchLe, 1);

    // P1-36：清除过滤条件（级别回"全部" + 清空关键字）。
    QPushButton *clearFilterPb = new QPushButton(tr("清除过滤"));
    clearFilterPb->setObjectName(QStringLiteral("linkButton"));
    clearFilterPb->setToolTip(tr("恢复显示全部日志"));
    connect(clearFilterPb, &QPushButton::clicked, this, [this]() {
        if (m_searchLe != nullptr) {
            m_searchLe->clear();
        }
        if (m_filterCb != nullptr) {
            const int allIndex = m_filterCb->findData(QStringLiteral("all"));
            if (allIndex >= 0) {
                m_filterCb->setCurrentIndex(allIndex);
            }
        }
        applyLogFilter();
    });
    toolbar->addWidget(clearFilterPb);

    // P1-36：命中计数与无匹配占位。
    m_countLabel = new QLabel(tr("显示 0 / 0 条"));
    m_countLabel->setObjectName(QStringLiteral("logCountLabel"));
    toolbar->addWidget(m_countLabel);
    connect(m_filterCb, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &LogDock::applyLogFilter);
    // #3：搜索输入防抖——逐键重放 5000 行是主要卡顿源，改为停键 200ms 后重放一次。
    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(200);
    connect(m_searchDebounce, &QTimer::timeout, this, &LogDock::onSearchDebounced);
    m_highlightDebounce = new QTimer(this);
    m_highlightDebounce->setSingleShot(true);
    m_highlightDebounce->setInterval(250);
    connect(m_highlightDebounce, &QTimer::timeout, this, [this]() {
        m_highlightDebounce->stop();
        if (m_browser == nullptr || m_filterKeyword.isEmpty()) {
            return;
        }
        // 文档到达 5000 块头部淘汰会失效旧选区偏移，此时做一次全量重扫；
        // 否则只从 m_highlightedPos 增量扫描新追加的文本并在本轮统一刷新一次。
        const bool needsFullScan = m_highlightDirty
            || m_highlightedPos > m_browser->document()->characterCount()
            || m_browser->document()->blockCount() >= 5000;
        applySearchHighlights(needsFullScan);
    });
    // 历史窗口标题/导出按钮状态每秒/每行都会变，节流到 150ms 刷新一次。
    m_historyTitleTimer = new QTimer(this);
    m_historyTitleTimer->setSingleShot(true);
    m_historyTitleTimer->setInterval(150);
    connect(m_historyTitleTimer, &QTimer::timeout, this, &LogDock::refreshHistoryDialogTitle);
    connect(m_searchLe, &QLineEdit::textChanged, this, [this]() {
        m_searchDebounce->start();
    });
    refreshFilterState();

    QPushButton *clearPb = new QPushButton(tr("清空日志"));
    clearPb->setObjectName(QStringLiteral("logClearButton"));
    clearPb->setToolTip(tr("清空运行日志，不影响历史提交（操作前确认）"));
    clearPb->setAccessibleName(tr("清空运行日志"));
    connect(clearPb, &QPushButton::clicked, this, [this]() {
        if (m_logEntries.empty()) {
            clearLog();
            return;
        }
        QMessageBox box(QMessageBox::Warning, tr("清空运行日志"),
                        tr("确定要清空当前 %1 条运行日志吗？（不影响历史提交记录）")
                            .arg(static_cast<int>(m_logEntries.size())),
                        QMessageBox::NoButton, this);
        QPushButton *cancelPb = box.addButton(tr("取消"), QMessageBox::RejectRole);
        QPushButton *okPb = box.addButton(tr("确认清空"), QMessageBox::DestructiveRole);
        cancelPb->setAutoDefault(false);
        okPb->setAutoDefault(false);
        box.setDefaultButton(cancelPb);
        cancelPb->setDefault(true);
        box.exec();
        if (box.clickedButton() == okPb) {
            clearLog();
        }
    });
    toolbar->addWidget(clearPb);

    QPushButton *exportLogPb = new QPushButton(tr("导出日志"));
    exportLogPb->setObjectName(QStringLiteral("logExportButton"));
    exportLogPb->setToolTip(tr("把当前显示的日志导出到文本文件"));
    exportLogPb->setAccessibleName(tr("导出运行日志"));
    connect(exportLogPb, &QPushButton::clicked, this, [this]() {
        exportTextToFile(QStringLiteral("yunying-log.txt"), m_browser->toPlainText(), this);
    });
    toolbar->addWidget(exportLogPb);

    QPushButton *historyPb = new QPushButton(tr("历史提交"));
    historyPb->setToolTip(tr("查看抢票/候补期间的历史提交记录"));
    historyPb->setAccessibleName(tr("历史提交"));
    connect(historyPb, &QPushButton::clicked, this, &LogDock::showHistoryDialog);
    toolbar->addWidget(historyPb);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(toolbar);
    layout->addLayout(contentRow, 1);

    // 历史提交窗口：和运行日志分开保留，抢票期间才有内容。
    m_historyDialog = new QDialog(this);
    m_historyDialog->setObjectName(QStringLiteral("logHistoryDialog"));
    m_historyDialog->setWindowTitle(tr("历史提交记录"));
    m_historyDialog->setWindowIcon(QIcon(QStringLiteral(":/icon/images/ticket.ico")));
    m_historyDialog->setMinimumSize(720, 480);
    m_historyDialog->resize(960, 600);
    m_historyBrowser = new QPlainTextEdit;
    m_historyBrowser->setObjectName(QStringLiteral("logHistoryBrowser"));
    m_historyBrowser->setAccessibleName(tr("历史提交记录列表"));
    m_historyBrowser->setReadOnly(true);
    m_historyBrowser->setPlaceholderText(tr("暂无历史提交记录；抢票/候补提交后会汇总在这里"));
    m_historyBrowser->document()->setMaximumBlockCount(5000);
    configureLogFont(m_historyBrowser);

    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->addWidget(m_historyBrowser);
    QHBoxLayout *hlayout = new QHBoxLayout;
    QPushButton *historyClearPb = new QPushButton(tr("清空"));
    historyClearPb->setObjectName(QStringLiteral("logHistoryClearButton"));
    historyClearPb->setToolTip(tr("清空全部历史提交记录（操作前会再次确认）"));
    historyClearPb->setAccessibleName(tr("清空历史提交记录"));
    connect(historyClearPb, &QPushButton::clicked, this, [this]() {
        if (m_pendingHistory.empty()) {
            m_historyBrowser->clear();
            refreshHistoryDialogTitle();
            return;
        }
        // L50：清空历史不可恢复，必须二次确认且默认“取消”、按钮不抢回车默认。
        QMessageBox box(QMessageBox::Warning, tr("清空历史提交记录"),
                        tr("确定要清空全部 %1 条历史提交记录吗？此操作不可恢复。")
                            .arg(static_cast<int>(m_pendingHistory.size())),
                        QMessageBox::NoButton, m_historyDialog);
        QPushButton *cancelPb = box.addButton(tr("取消"), QMessageBox::RejectRole);
        QPushButton *okPb = box.addButton(tr("确认清空"), QMessageBox::DestructiveRole);
        cancelPb->setAutoDefault(false);
        okPb->setAutoDefault(false);
        box.setDefaultButton(cancelPb);
        cancelPb->setDefault(true);
        box.exec();
        if (box.clickedButton() != okPb) {
            return;
        }
        // 历史窗口的清空必须同步清数据源，否则重开时旧行复活。
        m_pendingHistory.clear();
        m_historyBrowser->clear();
        refreshHistoryDialogTitle();
    });
    m_historyExportPb = new QPushButton(tr("导出"));
    m_historyExportPb->setObjectName(QStringLiteral("logHistoryExportButton"));
    m_historyExportPb->setToolTip(tr("把全部历史提交记录导出到文本文件"));
    m_historyExportPb->setAccessibleName(tr("导出历史提交记录"));
    m_historyExportPb->setEnabled(false);
    connect(m_historyExportPb, &QPushButton::clicked, this, [this]() {
        QStringList lines;
        lines.reserve(static_cast<int>(m_pendingHistory.size()));
        for (const auto &entry : m_pendingHistory) {
            lines.append(entry.first);
        }
        exportTextToFile(QStringLiteral("yunying-history.txt"),
                         lines.join(QLatin1Char('\n')), m_historyDialog);
    });
    hlayout->addStretch();
    hlayout->addWidget(m_historyExportPb);
    hlayout->addWidget(historyClearPb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    m_historyDialog->setLayout(vlayout);

    // P1-36：Ctrl+L 聚焦日志搜索框。
    auto *searchShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_L), this);
    connect(searchShortcut, &QShortcut::activated, this, [this]() {
        if (m_searchLe != nullptr) {
            m_searchLe->setFocus();
            m_searchLe->selectAll();
        }
    });
    positionFilterEmptyLabel();
    refreshHistoryDialogTitle();
}

QSize LogDock::sizeHint() const
{
    // 默认内容 sizeHint 约 222px（对应文本区约 192px、约 9 行）。
    // 内容 sizeHint 给到 246px，对应 Dock 总高约 280px、文本区约 214px（约 11 行），
    // 比旧默认略大但不挤占上方结果区；只覆盖 sizeHint、不改 minimumSizeHint，用户可自由拖调。
    return QSize(QWidget::sizeHint().width(), app::ui::kLogDockContentHeight);
}

bool LogDock::eventFilter(QObject *watched, QEvent *event)
{
    if (event != nullptr && event->type() == QEvent::Resize
            && m_browser != nullptr && watched == m_browser->viewport()) {
        positionFilterEmptyLabel();
    }
    return QWidget::eventFilter(watched, event);
}

void LogDock::appendLog(const QString &text, int level)
{
    const QString line = stampedLine(QDateTime::currentDateTime(), text);
    recordLine(line, QColor(), level);
    if (m_isFlowBusy && m_isFlowBusy()) {
        m_pendingHistory.emplace_back(line, QColor());
        while (m_pendingHistory.size() > 5000) {
            m_pendingHistory.pop_front();
        }
        if (m_historyDialog != nullptr && m_historyDialog->isVisible()) {
            appendLogLine(m_historyBrowser, line, effectiveLogColor(QColor(), level));
            scheduleHistoryTitleRefresh();
        }
    }
}

void LogDock::appendColorLog(const QString &text, const QColor &color, int level)
{
    recordLine(stampedLine(QDateTime::currentDateTime(), text), color, level);
}

void LogDock::onBusMessage(const QDateTime &timestamp, const QString &text, int level)
{
    // 时间戳是 post() 时在生产线程打的；这里绝不重新取当前时间。
    QString line = stampedLine(timestamp, text);
    if (m_showQueueLag) {
        const qint64 lagMs = timestamp.msecsTo(QDateTime::currentDateTime());
        if (lagMs > 0) {
            line += QStringLiteral(" (+%1ms)").arg(lagMs);
        }
    }
    recordLine(line, QColor(), level);
    if (m_isFlowBusy && m_isFlowBusy()) {
        m_pendingHistory.emplace_back(line, QColor());
        while (m_pendingHistory.size() > 5000) {
            m_pendingHistory.pop_front();
        }
        if (m_historyDialog != nullptr && m_historyDialog->isVisible()) {
            appendLogLine(m_historyBrowser, line, effectiveLogColor(QColor(), level));
            scheduleHistoryTitleRefresh();
        }
    }
}

void LogDock::recordLine(const QString &line, const QColor &color, int level)
{
    const bool matches = lineMatchesFilter(line, level);
    m_logEntries.push_back(LogEntry{line, color, level});
    if (matches) {
        ++m_shownCount;
    }
    while (m_logEntries.size() > 5000) {
        const auto &front = m_logEntries.front();
        if (lineMatchesFilter(front.line, front.level)) {
            --m_shownCount;
        }
        m_logEntries.pop_front();
    }
    if (matches) {
        appendLogLine(m_browser, line, effectiveLogColor(color, level));
        scheduleSearchHighlight();
    }
    refreshFilterFeedback();
}

void LogDock::refreshFilterState()
{
    m_filterMode = m_filterCb != nullptr ? m_filterCb->currentData().toString()
                                         : QStringLiteral("all");
    m_filterKeyword = m_searchLe != nullptr ? m_searchLe->text().trimmed() : QString();
    // L48：错误级别过滤读结构化 level；“只看抢票”与关键字仍走文本匹配。
    m_grabWords[0] = tr("抢票");
    m_grabWords[1] = tr("候补");
}

bool LogDock::lineMatchesFilter(const QString &line, int level) const
{
    if (m_filterMode == QStringLiteral("error")) {
        if (level < core::LogBus::LevelError) {
            return false;
        }
    } else if (m_filterMode == QStringLiteral("grab")
               && !(line.contains(m_grabWords[0]) || line.contains(m_grabWords[1]))) {
        return false;
    }
    return m_filterKeyword.isEmpty()
           || line.contains(m_filterKeyword, Qt::CaseInsensitive);
}

void LogDock::onSearchDebounced()
{
    applyLogFilter();
}

void LogDock::applyLogFilter()
{
    if (m_browser == nullptr) {
        return;
    }
    // 过滤状态在重放入口刷新一次，recordLine 的增量匹配复用它。
    refreshFilterState();
    // T10：清除过滤/切回全部/无错误时 focusErrorLogs 都会重复触发本函数；
    // 过滤二元组未变则无需清空重放最多 5000 行。
    if (m_filterAppliedOnce && m_appliedFilterMode == m_filterMode
        && m_appliedFilterKeyword == m_filterKeyword) {
        return;
    }
    m_filterAppliedOnce = true;
    m_appliedFilterMode = m_filterMode;
    m_appliedFilterKeyword = m_filterKeyword;
    m_browser->clear();
    m_shownCount = 0;
    // #3/T10：单游标批量插入并一次遍历完成计数，末尾统一滚动一次。
    appendLogLinesBatch(m_browser, m_logEntries, m_filterMode, m_filterKeyword,
                        m_grabWords, &m_shownCount);
    applySearchHighlights(true);
    refreshFilterFeedback();
}

void LogDock::scheduleSearchHighlight()
{
    if (m_browser == nullptr || m_filterKeyword.isEmpty()) {
        return;
    }
    if (m_highlightDebounce == nullptr) {
        applySearchHighlights(false);
        return;
    }
    // 节流而非重起：高刷日志期间定时器持续处于活动态，最多每 250ms 统一刷一次选区。
    if (!m_highlightDebounce->isActive()) {
        m_highlightDebounce->start();
    }
}

void LogDock::scheduleHistoryTitleRefresh()
{
    if (m_historyTitleTimer == nullptr) {
        refreshHistoryDialogTitle();
        return;
    }
    if (!m_historyTitleTimer->isActive()) {
        m_historyTitleTimer->start();
    }
}

void LogDock::applySearchHighlights(bool fullScan)
{
    if (m_browser == nullptr) {
        return;
    }
    if (fullScan || m_filterKeyword.isEmpty()) {
        m_extraSelections.clear();
        m_highlightedPos = 0;
        m_highlightDirty = false;
    }
    if (!m_filterKeyword.isEmpty()) {
        QTextDocument *doc = m_browser->document();
        const int charCount = doc->characterCount();
        // T9：文档达到 5000 块后头部淘汰会使旧选区偏移失效；逐行全量重扫
        // 会把每行成本放大到 6–30ms，改为置脏 + 250ms 去抖，一次突发只重扫一次。
        if (m_highlightedPos > charCount || doc->blockCount() >= 5000) {
            if (!fullScan) {
                if (!m_highlightDirty) {
                    m_highlightDirty = true;
                    if (m_highlightDebounce != nullptr) {
                        m_highlightDebounce->start();
                    }
                }
                return;
            }
            m_extraSelections.clear();
            m_highlightedPos = 0;
            m_highlightDirty = false;
        }
        QTextCursor cursor(doc);
        cursor.setPosition(m_highlightedPos);
        // 两个 QColor 提到循环外，避免逐命中构造颜色与格式对象。
        const QColor highlightBg =
            app::theme::color(app::theme::ColorRole::LogHighlightBackground);
        const QColor highlightFg =
            app::theme::color(app::theme::ColorRole::LogHighlightForeground);
        // Qt 6 的 QTextDocument::find 默认大小写不敏感（只有 FindCaseSensitively Flag）。
        while (!(cursor = doc->find(m_filterKeyword, cursor)).isNull()) {
            QTextEdit::ExtraSelection selection;
            selection.cursor = cursor;
            selection.format.setBackground(highlightBg);
            selection.format.setForeground(highlightFg);
            m_extraSelections.append(selection);
            cursor.setPosition(cursor.selectionEnd());
        }
        m_highlightedPos = charCount;
    }
    // 选区未变则不调用 setExtraSelections，避免无谓重排/重绘。
    if (m_extraSelections.size() == m_appliedSelections.size()) {
        bool same = true;
        for (int i = 0; i < m_extraSelections.size(); ++i) {
            if (m_extraSelections[i].cursor.selectionStart()
                    != m_appliedSelections[i].cursor.selectionStart()
                || m_extraSelections[i].cursor.selectionEnd()
                    != m_appliedSelections[i].cursor.selectionEnd()) {
                same = false;
                break;
            }
        }
        if (same) {
            return;
        }
    }
    m_appliedSelections = m_extraSelections;
    m_browser->setExtraSelections(m_extraSelections);
}

void LogDock::refreshFilterFeedback()
{
    if (m_browser == nullptr || m_countLabel == nullptr) {
        return;
    }
    const int total = static_cast<int>(m_logEntries.size());
    // 用真实条目计数，绝不把"没有匹配"占位写进文档（否则零命中变成 1/N 且污染复制）。
    const QString countText = tr("显示 %1 / %2 条").arg(m_shownCount).arg(total);
    if (m_countLabel->text() != countText) {
        m_countLabel->setText(countText);
    }
    const QString tipText = m_shownCount == 0 && total > 0
                                ? tr("没有匹配的日志，试试清除过滤或换个关键字")
                                : tr("按级别过滤与关键字搜索后的命中数");
    if (m_countLabel->toolTip() != tipText) {
        m_countLabel->setToolTip(tipText);
    }
    positionFilterEmptyLabel();
}

void LogDock::positionFilterEmptyLabel()
{
    if (m_filterEmptyLabel == nullptr || m_browser == nullptr) {
        return;
    }
    m_filterEmptyLabel->setGeometry(m_browser->viewport()->rect());
    // 过滤零命中才盖覆盖层；整体为空交给 QPlainTextEdit 原生 placeholderText 显示，
    // 两者不会叠字。
    if (m_shownCount == 0 && !m_logEntries.empty()) {
        m_filterEmptyLabel->setText(tr("没有匹配的日志，试试清除过滤或换个关键字"));
        m_filterEmptyLabel->show();
        m_filterEmptyLabel->raise();
    } else {
        m_filterEmptyLabel->hide();
    }
}

void LogDock::exportTextToFile(const QString &defaultName, const QString &content,
                               QWidget *parentWidget)
{
    const QString suggested = QDir::homePath() + QLatin1Char('/') + defaultName;
    const QString path = QFileDialog::getSaveFileName(
        parentWidget, tr("导出日志"), suggested,
        tr("文本文件 (*.txt *.log);;所有文件 (*)"));
    if (path.isEmpty()) {
        return;
    }
    // 写盘放线程池 + QSaveFile：5000 行同步写入不再阻塞 GUI 线程，失败时整文件回滚。
    QPointer<QWidget> parentGuard(parentWidget != nullptr ? parentWidget : this);
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, parentGuard, path]() {
        const QString errorText = watcher->result();
        watcher->deleteLater();
        if (!errorText.isEmpty()) {
            QMessageBox::warning(parentGuard.data(), tr("导出日志失败"),
                                 tr("无法写入文件：%1\n%2").arg(path, errorText));
        }
    });
    watcher->setFuture(QtConcurrent::run([path, content]() -> QString {
        QSaveFile file(path);
        file.setDirectWriteFallback(true);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return file.errorString();
        }
        {
            QTextStream out(&file);
            out << content;
            if (!content.endsWith(QLatin1Char('\n'))) {
                out << QLatin1Char('\n');
            }
            out.flush();
            if (out.status() != QTextStream::Ok || file.error() != QFileDevice::NoError) {
                return file.errorString();
            }
        }
        if (!file.commit()) {
            return file.errorString();
        }
        return QString();
    }));
}

void LogDock::updateLatency(int d)
{
    m_latencyChart->update(d);
}

void LogDock::refreshHistoryDialogTitle()
{
    if (m_historyDialog != nullptr) {
        m_historyDialog->setWindowTitle(m_pendingHistory.empty()
            ? tr("历史提交记录（空）")
            : tr("历史提交记录（%1 条）").arg(static_cast<int>(m_pendingHistory.size())));
        if (m_historyExportPb != nullptr) {
            m_historyExportPb->setEnabled(!m_pendingHistory.empty());
        }
    }
}

void LogDock::showHistoryDialog()
{
    // L50：惰性渲染——隐藏期间累积的行在打开时一次性批量回填，
    // 不再逐行 appendLogLine 触发 5000 次文本游标/布局更新。
    refreshHistoryDialogTitle();
    if (m_historyBrowser != nullptr) {
        QStringList lines;
        lines.reserve(static_cast<int>(m_pendingHistory.size()));
        for (const auto &entry : m_pendingHistory) {
            lines.append(entry.first);
        }
        m_historyBrowser->setUpdatesEnabled(false);
        m_historyBrowser->setPlainText(lines.join(QLatin1Char('\n')));
        m_historyBrowser->setUpdatesEnabled(true);
        m_historyBrowser->verticalScrollBar()->setValue(
            m_historyBrowser->verticalScrollBar()->maximum());
    }
    m_historyDialog->show();
    m_historyDialog->raise();
    m_historyDialog->activateWindow();
}

void LogDock::clearLog()
{
    m_browser->clear();
    m_logEntries.clear();
    m_shownCount = 0;
    m_extraSelections.clear();
    m_appliedSelections.clear();
    m_highlightedPos = 0;
    m_highlightDirty = false;
    m_browser->setExtraSelections(m_extraSelections);
    // "清空日志"只清当前运行日志，保留 m_pendingHistory 供"历史提交"查看。
    refreshFilterFeedback();
}

void LogDock::focusErrorLogs()
{
    // P1-36/L48：先看是否有结构化 Error 级日志，再切“只看错误”，无错误时回退“全部”。
    refreshFilterState();
    bool hasError = false;
    for (const auto &entry : m_logEntries) {
        if (entry.level >= core::LogBus::LevelError) {
            hasError = true;
            break;
        }
    }
    if (!hasError) {
        // 没有错误行：回退到"全部"，避免空白；搜索框保持现状供继续查找。
        if (m_filterCb != nullptr) {
            const int allIndex = m_filterCb->findData(QStringLiteral("all"));
            if (allIndex >= 0) {
                m_filterCb->setCurrentIndex(allIndex);
            }
        }
        applyLogFilter();
        return;
    }
    if (m_filterCb != nullptr) {
        const int index = m_filterCb->findData(QStringLiteral("error"));
        if (index >= 0 && m_filterCb->currentIndex() != index) {
            // currentIndexChanged 已连接 applyLogFilter，无需再手动重放一次。
            m_filterCb->setCurrentIndex(index);
            return;
        }
    }
    // 已经是错误过滤时仍需重放一次（可能关键字刚变化还没到防抖到期）。
    applyLogFilter();
}

void LogDock::setFlowBusyChecker(std::function<bool()> checker)
{
    m_isFlowBusy = std::move(checker);
}

void LogDock::setShowQueueLag(bool show)
{
    m_showQueueLag = show;
}

void LogDock::wireLogBus(core::LogBus *bus)
{
    connect(bus, &core::LogBus::messageLogged, this, &LogDock::onBusMessage,
            Qt::QueuedConnection);
    // R2-P1-14：订阅接上后回放启动早期（回滚提示、凭据解密失败等）暂存的日志。
    bus->flushBuffered();
}
