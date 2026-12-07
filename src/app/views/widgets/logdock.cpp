#include "app/views/widgets/logdock.h"

#include <QBrush>
#include <QDateTime>
#include <QDialog>
#include <QHBoxLayout>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QVBoxLayout>
#include <utility>

#include "app/charts/linechart.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

namespace {

const QColor kNormalLogColor(0, 139, 139);

// 全栏统一的时间戳格式（带毫秒），彩色日志与总线日志都用同一套，方便对比间隔。
QString stampedLine(const QDateTime &timestamp, const QString &text)
{
    return timestamp.toString(_("yyyy-MM-dd hh:mm:ss.zzz"))
        + QStringLiteral(" ") + text;
}

// 日志一律按纯文本追加：QTextBrowser::append() 会把看起来像 HTML 的文本当富文本，
// 服务端回包里的 <a> 等标签因此能影响日志栏样式，甚至连带影响后续行。
// 颜色必须写进插入字符的 QTextCharFormat；只调 setTextColor 会被随后定位光标的
// 动作按光标处的格式覆盖，导致彩色日志和整栏日志一起变黑。
void appendPlainLine(QTextBrowser *browser, const QString &line, const QColor &color)
{
    QTextCursor cursor(browser->document());
    cursor.movePosition(QTextCursor::End);
    if (!browser->document()->isEmpty()) {
        cursor.insertBlock();
    }
    QTextCharFormat format;
    format.setForeground(QBrush(color));
    cursor.insertText(line, format);
    browser->setTextCursor(cursor);
    browser->ensureCursorVisible();
}

} // namespace

LogDock::LogDock(QWidget *parent)
    : QWidget(parent)
{
    m_browser = new QTextBrowser;
    m_browser->document()->setMaximumBlockCount(5000);  // 长时间挂机时限制日志行数
    m_browser->setTextColor(QColor(0, 139, 139));
    m_browser->setOpenExternalLinks(true);

    m_latencyChart = new LineChartView;
    m_latencyChart->legendHide();

    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_browser);
    layout->addWidget(m_latencyChart);

    // 历史提交窗口：和运行日志分开保留，抢票期间才有内容。
    m_historyDialog = new QDialog(this);
    m_historyBrowser = new QTextBrowser;
    m_historyBrowser->document()->setMaximumBlockCount(5000);
    m_historyBrowser->setTextColor(QColor(0, 139, 139));
    m_historyBrowser->setOpenExternalLinks(true);

    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->addWidget(m_historyBrowser);
    QHBoxLayout *hlayout = new QHBoxLayout;
    QPushButton *clearPb = new QPushButton(tr("清空"));
    connect(clearPb, &QPushButton::clicked, m_historyBrowser, &QTextBrowser::clear);
    hlayout->addStretch();
    hlayout->addWidget(clearPb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    m_historyDialog->setLayout(vlayout);
}

void LogDock::appendLog(const QString &text)
{
    const QString line = stampedLine(QDateTime::currentDateTime(), text);
    appendPlainLine(m_browser, line, kNormalLogColor);
    if (m_isFlowBusy && m_isFlowBusy()) {
        appendPlainLine(m_historyBrowser, line, kNormalLogColor);
    }
}

void LogDock::appendColorLog(const QString &text, const QColor &color)
{
    appendPlainLine(m_browser, stampedLine(QDateTime::currentDateTime(), text), color);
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
    appendPlainLine(m_browser, line, kNormalLogColor);
    if (m_isFlowBusy && m_isFlowBusy()) {
        appendPlainLine(m_historyBrowser, line, kNormalLogColor);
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
}
