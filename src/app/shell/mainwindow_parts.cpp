#include "app/shell/mainwindow_parts.h"
#include "app/services/layout_metrics.h"
#include "app/services/theme.h"

#include <QAccessible>
#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QFontMetrics>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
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
        // 链接可键盘访问（Tab 聚焦 + 回车激活），不只鼠标可点。
        m_label->setTextInteractionFlags(Qt::LinksAccessibleByKeyboard
                                         | Qt::LinksAccessibleByMouse);
        m_label->setFocusPolicy(Qt::TabFocus);
        m_label->installEventFilter(this);
    }
}

void ToastPresenter::pauseTimer()
{
    if (m_toastTimer != nullptr && m_toastTimer->isActive()) {
        m_toastTimer->stop();
    }
}

void ToastPresenter::resumeTimer()
{
    if (m_toastTimer != nullptr && !m_hovered && !m_focused && m_label && m_label->isVisible()) {
        m_toastTimer->start();
    }
}

void ToastPresenter::restoreFocus()
{
    if (m_label != nullptr && m_label->hasFocus() && m_previousFocus != nullptr) {
        m_previousFocus->setFocus();
    }
    m_previousFocus.clear();
}

void ToastPresenter::applyWidthBounds()
{
    if (m_label == nullptr) {
        return;
    }
    // 横幅式宽度：短消息也铺到最小横幅宽，长消息最多占宿主宽度减去左右留白；
    // 宿主极窄时按可用宽度收敛，保证最小/最大宽度不冲突且不溢出宿主。
    const int hostWidth = m_host ? m_host->width() : 800;
    const int available = qMax(120, hostWidth - app::ui::kToastHostGutter);
    m_label->setMinimumWidth(qMin(app::ui::kToastMinWidth, available));
    m_label->setMaximumWidth(available);
}

bool ToastPresenter::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_label && event != nullptr) {
        switch (event->type()) {
        case QEvent::Enter:
            m_hovered = true;
            pauseTimer();
            break;
        case QEvent::Leave:
            m_hovered = false;
            resumeTimer();
            break;
        case QEvent::FocusIn:
            m_focused = true;
            if (QApplication::focusWidget() != m_label) {
                m_previousFocus = QApplication::focusWidget();
            }
            pauseTimer();
            break;
        case QEvent::FocusOut:
            m_focused = false;
            resumeTimer();
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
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
        // 合并时取最高严重度、保留可重试标志——否则连续错误被合并成 Info
        // 后失去红色与 [重试]/[查看日志] 链接，用户再也够不到恢复入口。
        if (m_toastQueue.size() >= 2) {
            const int pending = m_toastQueue.size() + 1;
            core::FeedbackSeverity worst = message.severity;
            // 只有所有可重试项的动作完全一致时才保留“重试”，否则退化为“查看日志”，
            // 避免把支付页重试混进余票查询。
            bool allSameAction = true;
            bool firstActionSet = false;
            bool anyRetryable = false;
            core::ToastAction commonAction = message.toastAction;
            auto collect = [&](const core::FeedbackMessage &m) {
                if (m.severity == core::FeedbackSeverity::Error) {
                    worst = core::FeedbackSeverity::Error;
                }
                if (!m.retryable) {
                    return;
                }
                anyRetryable = true;
                if (!firstActionSet) {
                    commonAction = m.toastAction;
                    firstActionSet = true;
                } else if (m.toastAction != commonAction) {
                    allSameAction = false;
                }
            };
            collect(message);
            for (const auto &queued : m_toastQueue) {
                collect(queued);
            }
            const bool retryable = anyRetryable && allSameAction;
            m_toastQueue.clear();
            m_toastQueue.append({tr("%1 条新消息").arg(pending), worst, retryable, commonAction});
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
    app::theme::setStyleProperty(m_label, app::theme::names::kErrorProperty, isError);
    // Qt 富文本不支持 CSS 的 color:inherit（会回落黑字或调色板 Link 蓝，在
    // #B91C1C / #1F2937 底上对比度仅 1.3–3.3:1）。链接显式用高对比色 + 下划线 + 加粗，
    // 并同步 QPalette::Link / LinkVisited，避免样式重算回落到默认蓝色。
    const QColor linkColor = app::theme::color(isError
        ? app::theme::ColorRole::ToastLinkOnError : app::theme::ColorRole::ToastLink);
    if (message.retryable || isError) {
        const QString action = !message.retryable
                                   ? QStringLiteral("log")
                                   : (message.toastAction == core::ToastAction::RetryPaymentPage
                                          ? QStringLiteral("retry-payment")
                                          : QStringLiteral("retry"));
        const QString label = message.retryable ? tr("重试") : tr("查看日志");
        m_label->setTextFormat(Qt::RichText);
        m_label->setText(tr("%1 <a href='%2' style='color:%3; text-decoration:underline; font-weight:bold;'>[%4]</a>")
                             .arg(message.text.toHtmlEscaped(), action, linkColor.name(), label));
    } else {
        m_label->setTextFormat(Qt::PlainText);
        m_label->setText(message.text);
    }
    QPalette toastPalette = m_label->palette();
    toastPalette.setColor(QPalette::Link, linkColor);
    toastPalette.setColor(QPalette::LinkVisited, linkColor);
    m_label->setPalette(toastPalette);
    applyWidthBounds();
    m_label->adjustSize();
    // 错误/可操作消息给更长阅读时间，避免链接还没看清就消失。
    m_toastTimer->setInterval(isError || message.retryable ? 8000 : 4000);
    m_label->setAccessibleName(message.text);
    // 动态错误需主动通知辅助技术，仅在可访问性启用时发。
    if (QAccessible::isActive() && isError) {
        QAccessibleEvent event(m_label, QAccessible::Alert);
        QAccessible::updateAccessibility(&event);
    }
    // 先 show 再 relocate（relocate 本身不再以 isVisible 早退），杜绝首弹落在
    // 默认 (0,0) 压住品牌与查询栏；再补一次 adjustSize + relocate 覆盖长文本换行尺寸。
    m_label->adjustSize();
    m_hovered = false;
    m_focused = false;
    m_previousFocus = QApplication::focusWidget();
    m_label->show();
    relocate();
    m_label->raise();
    if (m_toastTimer) {
        if (m_previousFocus == m_label) {
            m_previousFocus.clear();
        }
        m_toastTimer->start();
    }
}

void ToastPresenter::relocate()
{
    // 只判空指针，不以 isVisible() 早退，保证首次弹出与队列下一条都能正确定位。
    if (!m_label || !m_host) {
        return;
    }
    // 宿主宽度变化后同步宽度上下限，再按新宽度重新量高与居中。
    applyWidthBounds();
    m_label->adjustSize();
    m_label->move(qMax(8, (m_host->width() - m_label->width()) / 2),
                  qMax(8, m_host->height() - m_label->height() - app::ui::kToastBottomMargin));
}

void ToastPresenter::onTimeout()
{
    restoreFocus();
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
namespace {
// 确认/错误条正文滚动区的最大高度预算：超出后按整行换算高度并改为内部滚动。
constexpr int kPromptBodyMaxHeight = 160;
}

InlinePromptView::InlinePromptView(QWidget *prompt, QLabel *label, QPushButton *accept,
                                   QPushButton *cancel, QPushButton *retry, QObject *parent)
    : QObject(parent)
    , m_inlinePrompt(prompt)
    , m_inlinePromptLabel(label)
    , m_inlineAcceptPb(accept)
    , m_inlineCancelPb(cancel)
    , m_inlineRetryPb(retry)
{
    if (m_inlinePromptLabel != nullptr) {
        m_inlinePromptLabel->installEventFilter(this);
    }
    if (m_inlinePrompt != nullptr) {
        m_inlinePromptScroll = m_inlinePrompt->findChild<QScrollArea *>(
            QStringLiteral("inlinePromptScroll"));
    }
    connect(m_inlineAcceptPb, &QPushButton::clicked, this, [this]() {
        if (m_inlineIsError) {
            emit logRequested();
            hide();
            return;
        }
        settlePending(true);
    });
    connect(m_inlineCancelPb, &QPushButton::clicked, this, [this]() {
        if (m_inlineIsError) {
            hideWidget();
            return;
        }
        settlePending(false);
    });
    if (m_inlineRetryPb != nullptr) {
        connect(m_inlineRetryPb, &QPushButton::clicked, this, [this]() {
            // 确认条残留的 retry 按钮被误点时也必须结算挂起确认，
            // 否则 GrabController::m_confirmation 永久停在 Pending，开始抢票静默失效。
            settlePending(false);
            rejectPending();
            hideWidget();
            emit reloginRequested();
            emit retryActionRequested();
        });
    }
}

void InlinePromptView::setRejectHook(std::function<void()> hook)
{
    m_rejectHook = std::move(hook);
}

void InlinePromptView::configureRetry(const QString &label, bool visible)
{
    if (m_inlineRetryPb == nullptr) {
        return;
    }
    if (!label.isEmpty()) {
        m_inlineRetryPb->setText(label);
        m_inlineRetryPb->setAccessibleName(label);
    }
    m_inlineRetryPb->setVisible(visible && m_inlineIsError);
}

void InlinePromptView::syncLabelHeight()
{
    if (m_inlinePromptLabel == nullptr) {
        return;
    }
    const int width = m_inlinePromptLabel->width();
    if (width <= 0) {
        return;
    }
    // 多行 RichText 的 QLabel 在 QHBoxLayout 中会按旧宽度给出不足的高度，
    // 长内容（如 50 个车次）底部行被裁掉；按当前宽度锁死最小高度，避免被压缩。
    // 先清掉旧的最小高度再量：QLabel::heightForWidth 会受当前 minimumHeight 影响，
    // 长内容切回短内容时若不归零，会量出旧高度、滚动条一直残留。
    if (m_inlinePromptLabel->minimumHeight() != 0) {
        m_inlinePromptLabel->setMinimumHeight(0);
    }
    const int needed = m_inlinePromptLabel->heightForWidth(width);
    if (needed <= 0) {
        return;
    }
    if (m_inlinePromptLabel->minimumHeight() != needed) {
        m_inlinePromptLabel->setMinimumHeight(needed);
    }
    if (m_inlinePromptScroll != nullptr) {
        // 滚动区高度贴合内容；超过上限时按整行取上限，保证视口底部落在行边界上，
        // 否则固定 160px 这类非行高整数倍的高度会把最后一行切掉半截。
        const int lineHeight = qMax(1, m_inlinePromptLabel->fontMetrics().lineSpacing());
        const int maxLines = qMax(1, kPromptBodyMaxHeight / lineHeight);
        const int cap = maxLines * lineHeight;
        const int target = qMin(needed, cap);
        if (m_inlinePromptScroll->minimumHeight() != target
            || m_inlinePromptScroll->maximumHeight() != target) {
            m_inlinePromptScroll->setFixedHeight(target);
        }
        if (m_inlinePromptScroll->verticalScrollBar()->singleStep() != lineHeight) {
            m_inlinePromptScroll->verticalScrollBar()->setSingleStep(lineHeight);
        }
    }
}

bool InlinePromptView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_inlinePromptLabel
        && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange
            || event->type() == QEvent::StyleChange)) {
        syncLabelHeight();
    }
    return QObject::eventFilter(watched, event);
}

void InlinePromptView::applyErrorState()
{
    if (!m_inlinePrompt) {
        return;
    }
    app::theme::setStyleProperty(m_inlinePrompt, app::theme::names::kErrorProperty,
                                 m_inlineIsError);
}

void InlinePromptView::hideWidget()
{
    const bool wasError = m_inlineIsError;
    m_inlineIsError = false;
    if (m_inlinePrompt) {
        applyErrorState();
        m_inlinePrompt->hide();
    }
    if (m_inlineRetryPb != nullptr) {
        m_inlineRetryPb->hide();
    }
    if (m_promptVisible) {
        m_promptVisible = false;
        emit visibilityChanged(false);
    }
    if (wasError) {
        emit errorDismissed();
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
    syncLabelHeight();
    if (m_inlinePromptScroll != nullptr) {
        m_inlinePromptScroll->verticalScrollBar()->setValue(0);
    }
    m_inlineAcceptPb->setText(style == FlowPromptStyle::Question ? tr("开始抢票") : tr("确定"));
    m_inlineAcceptPb->setAccessibleName(m_inlineAcceptPb->text());
    m_inlineCancelPb->setText(tr("取消"));
    m_inlineCancelPb->setAccessibleName(tr("取消抢票"));
    // 从终态失败错误条直接点「开始抢票」时，必须清掉残留的 retry 按钮，
    // 否则同一行出现「重新登录/重试｜取消｜开始抢票」，误点会让确认永久悬挂。
    if (m_inlineRetryPb != nullptr) {
        m_inlineRetryPb->hide();
    }
    applyErrorState();
    m_inlinePrompt->show();
    if (!m_promptVisible) {
        m_promptVisible = true;
        emit visibilityChanged(true);
    }
    // 有副作用的操作：默认焦点放在"取消"，避免顺手回车就启动抢票。
    m_inlineCancelPb->setFocus();
}

void InlinePromptView::showError(const QString &title, const QString &message,
                                 bool terminalFlowFailure)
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
    syncLabelHeight();
    if (m_inlinePromptScroll != nullptr) {
        m_inlinePromptScroll->verticalScrollBar()->setValue(0);
    }
    m_inlineAcceptPb->setText(tr("查看日志"));
    m_inlineAcceptPb->setAccessibleName(tr("查看日志"));
    m_inlineCancelPb->setText(tr("关闭"));
    m_inlineCancelPb->setAccessibleName(tr("关闭提示"));
    if (m_inlineRetryPb != nullptr) {
        // 终态失败常驻横幅提供“重新登录/重试”，普通查询错误不出现。
        m_inlineRetryPb->setVisible(terminalFlowFailure);
    }
    applyErrorState();
    m_inlinePrompt->show();
    if (!m_promptVisible) {
        m_promptVisible = true;
        emit visibilityChanged(true);
    }
    // 错误条出现时主动聚焦关闭动作并播报，不再静默显示。
    m_inlineCancelPb->setFocus();
    if (QAccessible::isActive() && m_inlinePromptLabel != nullptr) {
        QAccessibleEvent event(m_inlinePromptLabel, QAccessible::Alert);
        QAccessible::updateAccessibility(&event);
    }
}

bool InlinePromptView::hasVisibleError() const
{
    return m_inlineIsError && m_inlinePrompt && m_inlinePrompt->isVisible();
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
    m_refreshHintTimer->start();
    updateHint();
}

void AutoRefreshController::setStateProvider(std::function<bool()> grabActive,
                                             std::function<bool()> roundActive)
{
    m_grabActiveProvider = std::move(grabActive);
    m_roundActiveProvider = std::move(roundActive);
    updateHint();
}

void AutoRefreshController::setBusyState(bool grabActive, bool roundActive)
{
    // 兼容旧 push 调用；有 provider 时 updateHint 以实时读取为准。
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
    }
}

void AutoRefreshController::updateHint()
{
    if (!m_enabled) {
        return;
    }
    // 有 provider 时实时读取，保证查询一结束提示立刻从“查询中延后”恢复。
    const bool grabActive = m_grabActiveProvider ? m_grabActiveProvider() : m_grabActive;
    const bool roundActive = m_roundActiveProvider ? m_roundActiveProvider() : m_roundActive;
    if (grabActive) {
        emit hintTextChanged(tr("抢票中暂停"));
    } else if (roundActive) {
        emit hintTextChanged(tr("查询中延后"));
    } else {
        // 用 QTimer 的单调剩余时间，校时后提示与实际触发始终一致。
        const int remaining = m_autoRefreshTimer->isActive()
            ? qMax(0, m_autoRefreshTimer->remainingTime() / 1000)
            : m_seconds;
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
                                           std::function<bool()> pending,
                                           std::function<int()> remainingSecs,
                                           std::function<QString()> targetText)
{
    m_active = std::move(active);
    m_pending = std::move(pending);
    m_remainingSecs = std::move(remainingSecs);
    m_targetText = std::move(targetText);
}

void GrabBannerPresenter::setActionButton(QPushButton *button, std::function<void()> onTriggered,
                                           const QString &pendingText, const QString &activeText,
                                           QWidget *host)
{
    m_actionButton = button;
    m_actionHost = host;
    m_onAction = std::move(onTriggered);
    m_actionPendingText = pendingText;
    m_actionActiveText = activeText;
    if (button != nullptr) {
        button->setObjectName(QStringLiteral("dangerButton"));
        QObject::connect(button, &QPushButton::clicked, this, [this]() {
            if (m_onAction) {
                m_onAction();
            }
        });
        button->hide();
    }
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
    if (m_actionButton) {
        m_actionButton->hide();
    }
    if (m_actionHost) {
        m_actionHost->hide();
    }
    if (m_bannerVisible) {
        m_bannerVisible = false;
        emit visibilityChanged(false);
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

void GrabBannerPresenter::setFlowBusyProvider(std::function<bool()> provider)
{
    m_flowBusy = std::move(provider);
}

void GrabBannerPresenter::setNextPollProvider(std::function<QString()> provider)
{
    m_nextPollText = std::move(provider);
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
        if (m_actionButton) {
            m_actionButton->hide();
        }
        if (m_bannerVisible) {
            m_bannerVisible = false;
            emit visibilityChanged(false);
        }
        return;
    }
    // 单调时钟毫秒差，跨午夜不会翻负；qMax 兜底防御任何异常回拨。
    const int elapsed = qMax(0, static_cast<int>(m_grabElapsed.elapsed() / 1000));
    const QString runtime = QStringLiteral("%1:%2:%3")
                                .arg(elapsed / 3600, 2, 10, QLatin1Char('0'))
                                .arg((elapsed / 60) % 60, 2, 10, QLatin1Char('0'))
                                .arg(elapsed % 60, 2, 10, QLatin1Char('0'));
    const bool pending = (m_pending && m_pending());
    if (m_actionButton) {
        m_actionButton->setText(pending ? m_actionPendingText : m_actionActiveText);
    }
    if (pending) {
        // 显示目标开抢时刻；临近开抢（≤3 分钟）才显示倒计时，
        // 避免长时间排队时每秒跳动的秒数喧宾夺主。
        QString text = tr("等待起售 · 已等待 %1").arg(runtime);
        if (m_targetText) {
            const QString target = m_targetText();
            if (!target.isEmpty()) {
                text += tr(" · %1 开抢").arg(target);
            }
        }
        if (m_remainingSecs) {
            const int remaining = m_remainingSecs();
            if (remaining > 0 && remaining <= 180) {
                text += tr(" · 剩余 %1:%2:%3")
                            .arg(remaining / 3600, 2, 10, QLatin1Char('0'))
                            .arg((remaining / 60) % 60, 2, 10, QLatin1Char('0'))
                            .arg(remaining % 60, 2, 10, QLatin1Char('0'));
            }
        }
        m_grabBanner->setText(text);
    } else if (m_flowBusy && m_flowBusy()) {
        // 提交/候补阻塞期间停止计次，避免横幅显示"下次 Ns"误导用户。
        m_grabBanner->setText(tr("提交中/候选中 · 等待结果 · 已运行 %1").arg(runtime));
    } else {
        // 优先展示控制器真实节拍；随机间隔给区间，固定间隔给剩余约数。
        const QString next = m_nextPollText ? m_nextPollText()
            : tr("约 %1s 后").arg(qMax(1, m_grabIntervalMs / 1000));
        m_grabBanner->setText(tr("抢票中 · 第 %1 次 · %2 · 已运行 %3")
                                  .arg(m_grabRounds).arg(next).arg(runtime));
    }
    m_grabBanner->show();
    m_grabBanner->raise();
    if (m_actionHost) {
        m_actionHost->show();
    }
    if (m_actionButton) {
        m_actionButton->show();
    }
    if (!m_bannerVisible) {
        m_bannerVisible = true;
        emit visibilityChanged(true);
    }
}

} // namespace app
