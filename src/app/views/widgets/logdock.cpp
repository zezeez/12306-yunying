#include "app/views/widgets/logdock.h"

#include <QBrush>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QVBoxLayout>
#include <utility>

#include "app/charts/linechart.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

namespace {

// 全栏统一的时间戳格式（带毫秒），彩色日志与总线日志都用同一套，方便对比间隔。
QString stampedLine(const QDateTime &timestamp, const QString &text)
{
    return timestamp.toString(_("yyyy-MM-dd hh:mm:ss.zzz"))
        + QStringLiteral(" ") + text;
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

} // namespace

LogDock::LogDock(QWidget *parent)
    : QWidget(parent)
{
    m_browser = new QPlainTextEdit;
    m_browser->setObjectName(QStringLiteral("logBrowser"));
    m_browser->setReadOnly(true);
    m_browser->document()->setMaximumBlockCount(5000);  // 长时间挂机时限制日志行数

    m_latencyChart = new LineChartView;
    m_latencyChart->legendHide();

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
    m_searchLe->setPlaceholderText(tr("搜索日志"));
    m_searchLe->setToolTip(tr("按关键字过滤日志"));
    m_searchLe->setAccessibleName(tr("搜索日志"));
    toolbar->addWidget(m_filterCb);
    toolbar->addWidget(m_searchLe, 1);
    connect(m_filterCb, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &LogDock::applyLogFilter);
    connect(m_searchLe, &QLineEdit::textChanged, this, &LogDock::applyLogFilter);

    QPushButton *clearPb = new QPushButton(tr("清空日志"));
    clearPb->setToolTip(tr("清空运行日志，不影响历史提交"));
    clearPb->setAccessibleName(tr("清空运行日志"));
    connect(clearPb, &QPushButton::clicked, this, &LogDock::clearLog);
    toolbar->addWidget(clearPb);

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
    m_historyBrowser = new QPlainTextEdit;
    m_historyBrowser->setObjectName(QStringLiteral("logHistoryBrowser"));
    m_historyBrowser->setReadOnly(true);
    m_historyBrowser->document()->setMaximumBlockCount(5000);

    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->addWidget(m_historyBrowser);
    QHBoxLayout *hlayout = new QHBoxLayout;
    QPushButton *historyClearPb = new QPushButton(tr("清空"));
    connect(historyClearPb, &QPushButton::clicked, m_historyBrowser, &QPlainTextEdit::clear);
    hlayout->addStretch();
    hlayout->addWidget(historyClearPb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    m_historyDialog->setLayout(vlayout);
}

void LogDock::appendLog(const QString &text)
{
    const QString line = stampedLine(QDateTime::currentDateTime(), text);
    recordLine(line);
    if (m_isFlowBusy && m_isFlowBusy()) {
        appendLogLine(m_historyBrowser, line, QColor());
    }
}

void LogDock::appendColorLog(const QString &text, const QColor &color)
{
    recordLine(stampedLine(QDateTime::currentDateTime(), text), color);
}

void LogDock::onBusMessage(const QDateTime &timestamp, const QString &text)
{
    // 时间戳是 post() 时在生产线程打的；这里绝不重新取当前时间。
    QString line = stampedLine(timestamp, text);
    if (m_showQueueLag) {
        const qint64 lagMs = timestamp.msecsTo(QDateTime::currentDateTime());
        if (lagMs > 0) {
            line += QStringLiteral(" (+%1ms)").arg(lagMs);
        }
    }
    recordLine(line);
    if (m_isFlowBusy && m_isFlowBusy()) {
        appendLogLine(m_historyBrowser, line, QColor());
    }
}

void LogDock::recordLine(const QString &line, const QColor &color)
{
    m_logEntries.emplace_back(line, color);
    while (m_logEntries.size() > 5000) {
        m_logEntries.pop_front();
    }
    if (lineMatchesFilter(line)) {
        appendLogLine(m_browser, line, color);
    }
}

bool LogDock::lineMatchesFilter(const QString &line) const
{
    const QString mode = m_filterCb != nullptr ? m_filterCb->currentData().toString()
                                               : QStringLiteral("all");
    if (mode == QStringLiteral("error")) {
        const bool isError = line.contains(tr("失败")) || line.contains(tr("错误"))
                             || line.contains(tr("异常")) || line.contains(tr("超时"));
        if (!isError) {
            return false;
        }
    } else if (mode == QStringLiteral("grab")
               && !(line.contains(tr("抢票")) || line.contains(tr("候补")))) {
        return false;
    }
    const QString keyword = m_searchLe != nullptr ? m_searchLe->text().trimmed() : QString();
    return keyword.isEmpty() || line.contains(keyword, Qt::CaseInsensitive);
}

void LogDock::applyLogFilter()
{
    if (m_browser == nullptr) {
        return;
    }
    m_browser->clear();
    for (const auto &entry : m_logEntries) {
        if (lineMatchesFilter(entry.first)) {
            appendLogLine(m_browser, entry.first, entry.second);
        }
    }
}

void LogDock::updateLatency(int d)
{
    m_latencyChart->update(d);
}

void LogDock::showHistoryDialog()
{
    m_historyDialog->show();
    m_historyDialog->raise();
    m_historyDialog->activateWindow();
}

void LogDock::clearLog()
{
    m_browser->clear();
    m_logEntries.clear();
}

void LogDock::focusErrorLogs()
{
    if (m_filterCb != nullptr) {
        const int index = m_filterCb->findData(QStringLiteral("error"));
        if (index >= 0 && m_filterCb->currentIndex() != index) {
            m_filterCb->setCurrentIndex(index);
        }
    }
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
