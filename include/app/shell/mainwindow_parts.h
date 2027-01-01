#ifndef APP_SHELL_MAINWINDOW_PARTS_H
#define APP_SHELL_MAINWINDOW_PARTS_H

#include <QDateTime>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>

#include <functional>
#include <utility>

#include "app/flows/flow_signals.h"
#include "core/protocol/feedback.h"

class QLabel;
class QPushButton;
class QScrollArea;
class QTimer;
class QWidget;

namespace app {

// 底部浮出式轻提示：队列/合并/4 秒收口都在这里，MainWindow 只转发意图。
class ToastPresenter : public QObject
{
    Q_OBJECT
public:
    ToastPresenter(QLabel *label, QWidget *host, QObject *parent = nullptr);

    void show(const core::FeedbackMessage &message);
    void showNow(const core::FeedbackMessage &message);
    void relocate();
    bool isShowing() const;

signals:
    void linkActivated(const QString &link);

private slots:
    void onTimeout();

protected:
    // 悬停或键盘聚焦时暂停自动收起，避免焦点随 Toast 消失而丢失。
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void pauseTimer();
    void resumeTimer();
    void restoreFocus();
    void applyWidthBounds();

    QPointer<QLabel> m_label;
    QPointer<QWidget> m_host;
    QTimer *m_toastTimer = nullptr;
    QList<core::FeedbackMessage> m_toastQueue;
    core::FeedbackMessage m_currentToast;
    bool m_hovered = false;
    bool m_focused = false;
    QPointer<QWidget> m_previousFocus;
};

// 结果区顶部非模态确认/错误条：挂起回调只在 presenter 内结算，
// 避免 MainWindow 在错误覆盖确认时漏掉 cb(false) 导致抢票永久失效。
class InlinePromptView : public QObject
{
    Q_OBJECT
public:
    InlinePromptView(QWidget *prompt, QLabel *label, QPushButton *accept,
                     QPushButton *cancel, QPushButton *retry = nullptr,
                     QObject *parent = nullptr);

    void setRejectHook(std::function<void()> hook);
    void showConfirmation(const QString &title, const QString &question,
                          FlowPromptStyle style, const FlowConfirmation &onYes);
    // terminalFlowFailure=true 时展示“重新登录/重试”动作，并把错误条标记为终态失败。
    void showError(const QString &title, const QString &message,
                   bool terminalFlowFailure = false);
    // 按失败类别设置右侧动作按钮（重新登录 / 重试 / 隐藏）。
    void configureRetry(const QString &label, bool visible);
    // 仅当当前是错误提示时收起，不结算挂起的确认、不触发 reject hook。
    void hideError();
    void hide();
    bool hasVisibleError() const;
    bool hasPendingConfirmation() const { return m_pendingConfirmation != nullptr; }

signals:
    void accepted();
    void cancelled();
    void logRequested();
    void reloginRequested();
    void retryActionRequested();
    void errorDismissed();
    // 确认/错误条显隐变化：MainWindow 据此同步 ResultNoticeCenter 的 active 状态，
    // 否则通知中心每秒 refresh 会把未登记 active 的控件重新隐藏。
    void visibilityChanged(bool visible);

private:
    void settlePending(bool yes);
    void rejectPending();
    void hideWidget();
    void applyErrorState();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void syncLabelHeight();

    QPointer<QWidget> m_inlinePrompt;
    QPointer<QLabel> m_inlinePromptLabel;
    QPointer<QScrollArea> m_inlinePromptScroll;
    QPointer<QPushButton> m_inlineAcceptPb;
    QPointer<QPushButton> m_inlineCancelPb;
    QPointer<QPushButton> m_inlineRetryPb;
    FlowConfirmation m_pendingConfirmation;
    bool m_inlineIsError = false;
    bool m_promptVisible = false;
    std::function<void()> m_rejectHook;
};

// 查询条自动刷新：节拍、倒计时提示与忙态跳过都收在这里；
// MainWindow 只把 "该查了" 和提示文案接到面板。
class AutoRefreshController : public QObject
{
    Q_OBJECT
public:
    explicit AutoRefreshController(QObject *parent = nullptr);

    void configure(bool enabled, int seconds);
    // 状态提供者：每次 1Hz 刷新时实时读取 grab/round 忙态，避免 push 式
    // setBusyState(false) 漏调用导致提示永久停在“查询中延后”。
    void setStateProvider(std::function<bool()> grabActive, std::function<bool()> roundActive);
    void setBusyState(bool grabActive, bool roundActive);

signals:
    void refreshDue();
    void hintTextChanged(const QString &text);

private slots:
    void onRefreshTimeout();
    void updateHint();

private:
    QTimer *m_autoRefreshTimer = nullptr;
    QTimer *m_refreshHintTimer = nullptr;
    bool m_enabled = false;
    int m_seconds = 0;
    bool m_grabActive = false;
    bool m_roundActive = false;
    std::function<bool()> m_grabActiveProvider;
    std::function<bool()> m_roundActiveProvider;
};

// 主区域抢票横幅：状态文案、轮次、下次刷新倒计时、单调时钟运行时长。
class GrabBannerPresenter : public QObject
{
    Q_OBJECT
public:
    explicit GrabBannerPresenter(QLabel *banner, QObject *parent = nullptr);

    void setStateProvider(std::function<bool()> active, std::function<bool()> pending,
                          std::function<int()> remainingSecs = {},
                          std::function<QString()> targetText = {});
    // 横幅自带停止/取消按钮，清单折叠时仍能停抢票。
    // 按钮显隐与文案跟随横幅状态；回调只在点击时触发（幂等 stopGrab）。
    void setActionButton(QPushButton *button, std::function<void()> onTriggered,
                         const QString &pendingText, const QString &activeText,
                         QWidget *host = nullptr);
    void startRound();
    void stop();
    void beginPending();
    void endPending();
    void noteRound();
    void noteInterval(int ms);
    // 下单/候补提交中：暂停轮次计数并显示"提交中/候选中"。
    void setFlowBusyProvider(std::function<bool()> provider);
    // 由 GrabController 暴露真实轮询节拍文案（随机间隔显示区间，
    // 固定间隔显示剩余约数），取代旧的 elapsed % period 推算。
    void setNextPollProvider(std::function<QString()> provider);
    void refresh();

    bool timerActive() const;
    const QElapsedTimer &elapsed() const { return m_grabElapsed; }

signals:
    // 横幅宿主显隐变化：通知中心据此登记 active，避免每秒 refresh 误隐藏。
    void visibilityChanged(bool visible);

private:
    QPointer<QLabel> m_grabBanner;
    QPointer<QPushButton> m_actionButton;
    QPointer<QWidget> m_actionHost;   // 容器：横幅与按钮一起显隐，避免留空条
    bool m_bannerVisible = false;
    std::function<void()> m_onAction;
    QString m_actionPendingText;
    QString m_actionActiveText;
    QTimer *m_grabBannerTimer = nullptr;
    QElapsedTimer m_grabElapsed;
    int m_grabRounds = 0;
    int m_grabIntervalMs = 1000;
    std::function<bool()> m_active;
    std::function<bool()> m_pending;
    std::function<int()> m_remainingSecs;
    std::function<QString()> m_targetText;
    std::function<bool()> m_flowBusy;
    std::function<QString()> m_nextPollText;
};

} // namespace app

#endif // APP_SHELL_MAINWINDOW_PARTS_H
