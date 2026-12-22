#include "app/shell/mainwindow_parts.h"

#include <QElapsedTimer>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QWidget>

#include <QtGlobal>

namespace app {

// ---------------------------------------------------------------------------
// ToastPresenter
// ---------------------------------------------------------------------------
ToastPresenter::ToastPresenter(QLabel *label, QWidget *host, QObject *parent)
    : QObject(parent)
    , m_label(label)
    , m_host(host)
{
    m_toastTimer = new QTimer(this);
    m_toastTimer->setSingleShot(true);
    m_toastTimer->setInterval(4000);
    connect(m_toastTimer, &QTimer::timeout, this, &ToastPresenter::onTimeout);
    if (m_label) {
        connect(m_label, &QLabel::linkActivated, this, &ToastPresenter::linkActivated);
    }
}

bool ToastPresenter::isShowing() const
{
    return m_toastTimer != nullptr && m_toastTimer->isActive();
}

void ToastPresenter::show(const core::FeedbackMessage &message)
{
    if (!m_label || message.text.isEmpty()) {
        return;
    }
    if (isShowing()) {
        // 正在显示：排队；超过 3 条后合并，避免连续消息互相覆盖。
        if (m_toastQueue.size() >= 2) {
            const int pending = m_toastQueue.size() + 1;
            m_toastQueue.clear();
            m_toastQueue.append({tr("%1 条新消息").arg(pending), core::FeedbackSeverity::Info,
                                 false});
        } else {
            m_toastQueue.append(message);
        }
        return;
    }
    showNow(message);
}

void ToastPresenter::showNow(const core::FeedbackMessage &message)
{
    if (!m_label) {
        return;
    }
    m_currentToast = message;
    const bool isError = message.severity == core::FeedbackSeverity::Error;
    m_label->setProperty("error", isError);
    if (message.retryable || isError) {
        const QString action = message.retryable ? QStringLiteral("retry") : QStringLiteral("log");
        const QString label = message.retryable ? tr("重试") : tr("查看日志");
        m_label->setTextFormat(Qt::RichText);
        m_label->setText(tr("%1 <a href='%2' style='text-decoration:none;color:inherit'>[%3]</a>")
                             .arg(message.text.toHtmlEscaped(), action, label));
    } else {
        m_label->setTextFormat(Qt::PlainText);
        m_label->setText(message.text);
    }
    m_label->style()->unpolish(m_label);
    m_label->style()->polish(m_label);
    m_label->adjustSize();
    m_label->setMaximumWidth(qMax(240, (m_host ? m_host->width() : 800) - 80));
    m_label->adjustSize();
    relocate();
    m_label->raise();
    m_label->show();
    if (m_toastTimer) {
        m_toastTimer->start();
    }
}

void ToastPresenter::relocate()
{
    if (!m_label || !m_host || !m_label->isVisible()) {
        return;
    }
    m_label->move(qMax(8, (m_host->width() - m_label->width()) / 2),
                  qMax(8, m_host->height() - m_label->height() - 24));
}

void ToastPresenter::onTimeout()
{
    if (m_label) {
        m_label->hide();
    }
    if (!m_toastQueue.isEmpty()) {
        const core::FeedbackMessage next = m_toastQueue.takeFirst();
        QTimer::singleShot(0, this, [this, next]() { showNow(next); });
    }
}

// ---------------------------------------------------------------------------
// InlinePromptView
// ---------------------------------------------------------------------------
InlinePromptView::InlinePromptView(QWidget *prompt, QLabel *label, QPushButton *accept,
                                   QPushButton *cancel, QObject *parent)
    : QObject(parent)
    , m_inlinePrompt(prompt)
    , m_inlinePromptLabel(label)
    , m_inlineAcceptPb(accept)
    , m_inlineCancelPb(cancel)
{
    connect(m_inlineAcceptPb, &QPushButton::clicked, this, [this]() {
        if (m_inlineIsError) {
            emit logRequested();
            hide();
            return;
        }
        settlePending(true);
    });
    connect(m_inlineCancelPb, &QPushButton::clicked, this, [this]() { settlePending(false); });
}

void InlinePromptView::setRejectHook(std::function<void()> hook)
{
    m_rejectHook = std::move(hook);
}

void InlinePromptView::applyErrorState()
{
    if (!m_inlinePrompt) {
        return;
    }
    m_inlinePrompt->setProperty("error", m_inlineIsError);
    m_inlinePrompt->style()->unpolish(m_inlinePrompt);
    m_inlinePrompt->style()->polish(m_inlinePrompt);
}

void InlinePromptView::hideWidget()
{
    m_inlineIsError = false;
    if (m_inlinePrompt) {
        applyErrorState();
        m_inlinePrompt->hide();
    }
}

void InlinePromptView::rejectPending()
{
    if (m_rejectHook) {
        m_rejectHook();
    }
}

void InlinePromptView::settlePending(bool yes)
{
    const FlowConfirmation cb = std::move(m_pendingConfirmation);
    m_pendingConfirmation = nullptr;
    hideWidget();
    if (cb) {
        cb(yes);
    }
}

void InlinePromptView::showConfirmation(const QString &title, const QString &question,
                                        FlowPromptStyle style, const FlowConfirmation &onYes)
{
    if (!m_inlinePrompt) {
        if (onYes) {
            onYes(false);
        }
        return;
    }
    m_inlineIsError = false;
    m_pendingConfirmation = onYes;
    m_inlinePromptLabel->setTextFormat(Qt::RichText);
    m_inlinePromptLabel->setText(tr("<b>%1</b><br>%2").arg(title.toHtmlEscaped(), question));
    m_inlineAcceptPb->setText(style == FlowPromptStyle::Question ? tr("开始抢票") : tr("确定"));
    m_inlineAcceptPb->setAccessibleName(m_inlineAcceptPb->text());
    m_inlineCancelPb->setText(tr("取消"));
    m_inlineCancelPb->setAccessibleName(tr("取消抢票"));
    applyErrorState();
    m_inlinePrompt->show();
    // 有副作用的操作：默认焦点放在"取消"，避免顺手回车就启动抢票。
    m_inlineCancelPb->setFocus();
}

void InlinePromptView::showError(const QString &title, const QString &message)
{
    // 确认条被错误提示覆盖时，必须以 cb(false) 结算挂起的确认，
    // 否则 GrabController 的确认标志永不复位，「开始抢票」本次运行永久失效。
    settlePending(false);
    rejectPending();
    if (!m_inlinePrompt) {
        return;
    }
    m_inlineIsError = true;
    m_inlinePromptLabel->setTextFormat(Qt::RichText);
    m_inlinePromptLabel->setText(
        tr("<b>%1</b><br>%2").arg(title.toHtmlEscaped(), message.toHtmlEscaped()));
    m_inlineAcceptPb->setText(tr("查看日志"));
    m_inlineAcceptPb->setAccessibleName(tr("查看日志"));
    m_inlineCancelPb->setText(tr("关闭"));
    m_inlineCancelPb->setAccessibleName(tr("关闭提示"));
    applyErrorState();
    m_inlinePrompt->show();
}

void InlinePromptView::hideError()
{
    // 新查询开始/成功时收起上一次的错误条；错误态没有挂起确认，
    // 直接隐藏即可，不能走 settlePending/rejectPending 误伤确认流程。
    if (!m_inlineIsError) {
        return;
    }
    if (m_inlinePrompt) {
        hideWidget();
    }
}

void InlinePromptView::hide()
{
    settlePending(false);
    rejectPending();
}

// ---------------------------------------------------------------------------
// AutoRefreshController
// ---------------------------------------------------------------------------
AutoRefreshController::AutoRefreshController(QObject *parent)
    : QObject(parent)
{
    m_autoRefreshTimer = new QTimer(this);
    m_autoRefreshTimer->setSingleShot(true);
    connect(m_autoRefreshTimer, &QTimer::timeout, this, &AutoRefreshController::onRefreshTimeout);

    m_refreshHintTimer = new QTimer(this);
    m_refreshHintTimer->setInterval(1000);
    connect(m_refreshHintTimer, &QTimer::timeout, this, &AutoRefreshController::updateHint);
}

void AutoRefreshController::configure(bool enabled, int seconds)
{
    m_enabled = enabled && seconds > 0;
    m_seconds = m_enabled ? seconds : 0;
    if (!m_enabled) {
        m_autoRefreshTimer->stop();
        m_refreshHintTimer->stop();
        emit hintTextChanged(tr("已关闭"));
        return;
    }
    m_autoRefreshTimer->start(m_seconds * 1000);
    m_nextRefreshAt = QDateTime::currentDateTime().addSecs(m_seconds);
    m_refreshHintTimer->start();
    updateHint();
}

void AutoRefreshController::setBusyState(bool grabActive, bool roundActive)
{
    m_grabActive = grabActive;
    m_roundActive = roundActive;
    updateHint();
}

void AutoRefreshController::onRefreshTimeout()
{
    // 忙态跳过由 queryTicket 统一判定；这里只维持节拍，避免抢票结束后停摆。
    emit refreshDue();
    if (m_enabled) {
        m_autoRefreshTimer->start();
        m_nextRefreshAt = QDateTime::currentDateTime().addSecs(m_seconds);
    }
}

void AutoRefreshController::updateHint()
{
    if (!m_enabled) {
        return;
    }
    if (m_grabActive) {
        emit hintTextChanged(tr("抢票中暂停"));
    } else if (m_roundActive) {
        emit hintTextChanged(tr("查询中延后"));
    } else {
        const int remaining = qMax(0, QDateTime::currentDateTime().secsTo(m_nextRefreshAt));
        emit hintTextChanged(tr("%1s 后刷新").arg(remaining));
    }
}

// ---------------------------------------------------------------------------
// GrabBannerPresenter
// ---------------------------------------------------------------------------
GrabBannerPresenter::GrabBannerPresenter(QLabel *banner, QObject *parent)
    : QObject(parent)
    , m_grabBanner(banner)
{
    m_grabBannerTimer = new QTimer(this);
    m_grabBannerTimer->setInterval(1000);
    connect(m_grabBannerTimer, &QTimer::timeout, this, &GrabBannerPresenter::refresh);
}

void GrabBannerPresenter::setStateProvider(std::function<bool()> active,
                                           std::function<bool()> pending)
{
    m_active = std::move(active);
    m_pending = std::move(pending);
}

void GrabBannerPresenter::startRound()
{
    m_grabRounds = 0;
    m_grabElapsed.restart();
    m_grabBannerTimer->start();
}

void GrabBannerPresenter::stop()
{
    m_grabBannerTimer->stop();
    if (m_grabBanner) {
        m_grabBanner->hide();
    }
}

void GrabBannerPresenter::beginPending()
{
    m_grabElapsed.restart();
    m_grabBannerTimer->start();
}

void GrabBannerPresenter::endPending()
{
    stop();
}

void GrabBannerPresenter::noteRound()
{
    ++m_grabRounds;
}

void GrabBannerPresenter::noteInterval(int ms)
{
    m_grabIntervalMs = ms;
}

bool GrabBannerPresenter::timerActive() const
{
    return m_grabBannerTimer != nullptr && m_grabBannerTimer->isActive();
}

void GrabBannerPresenter::refresh()
{
    if (!m_grabBanner || !m_active || !m_active()) {
        if (m_grabBanner) {
            m_grabBanner->hide();
        }
        return;
    }
    // N83：单调时钟毫秒差，跨午夜不会翻负；qMax 兜底防御任何异常回拨。
    const int elapsed = qMax(0, static_cast<int>(m_grabElapsed.elapsed() / 1000));
    const QString runtime = QStringLiteral("%1:%2:%3")
                                .arg(elapsed / 3600, 2, 10, QLatin1Char('0'))
                                .arg((elapsed / 60) % 60, 2, 10, QLatin1Char('0'))
                                .arg(elapsed % 60, 2, 10, QLatin1Char('0'));
    if (m_pending && m_pending()) {
        m_grabBanner->setText(tr("等待起售（可取消） · 已等待 %1").arg(runtime));
    } else {
        const int period = qMax(1, m_grabIntervalMs / 1000);
        const int next = period - (elapsed % period);
        m_grabBanner->setText(tr("抢票中 · 第 %1 次 · 下次 %2s · 已运行 %3")
                                  .arg(m_grabRounds)
                                  .arg(next)
                                  .arg(runtime));
    }
    m_grabBanner->show();
    m_grabBanner->raise();
}

} // namespace app
