#include "app/shell/result_noticecenter.h"

#include <QDateTime>
#include <QLabel>
#include <QWidget>

#include <algorithm>

namespace app {

ResultNoticeCenter::ResultNoticeCenter(QLabel *overflowLabel, QObject *parent)
    : QObject(parent)
    , m_overflowLabel(overflowLabel)
{
}

void ResultNoticeCenter::registerNotice(QWidget *widget, int priority,
                                        std::function<bool()> isActive)
{
    if (widget == nullptr) {
        return;
    }
    for (auto &notice : m_notices) {
        if (notice.widget == widget) {
            notice.priority = priority;
            notice.isActive = std::move(isActive);
            refresh();
            return;
        }
    }
    m_notices.push_back(Notice{widget, priority, false, 0, std::move(isActive)});
    widget->hide();
}

void ResultNoticeCenter::setActive(QWidget *widget, bool active)
{
    for (auto &notice : m_notices) {
        if (notice.widget == widget) {
            notice.active = active;
            if (!active) {
                notice.expiresAtMs = 0;
            }
            refresh();
            return;
        }
    }
    // 未注册控件退回直接显隐，避免静默丢失调用。
    if (widget != nullptr) {
        widget->setVisible(active);
    }
}

bool ResultNoticeCenter::isActive(QWidget *widget) const
{
    for (const auto &notice : m_notices) {
        if (notice.widget == widget) {
            return notice.active;
        }
    }
    return widget != nullptr && !widget->isHidden();
}

void ResultNoticeCenter::setTtl(QWidget *widget, qint64 ttlMs)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto &notice : m_notices) {
        if (notice.widget == widget) {
            notice.active = ttlMs > 0;
            notice.expiresAtMs = ttlMs > 0 ? now + ttlMs : 0;
            refresh();
            return;
        }
    }
}

void ResultNoticeCenter::refresh()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::vector<Notice *> active;
    for (auto &notice : m_notices) {
        if (notice.expiresAtMs > 0 && now >= notice.expiresAtMs) {
            notice.active = false;
            notice.expiresAtMs = 0;
        }
        const bool predicateOk = !notice.isActive || notice.isActive();
        if (notice.active && predicateOk && notice.widget != nullptr) {
            active.push_back(&notice);
        }
    }
    std::sort(active.begin(), active.end(),
              [](const Notice *a, const Notice *b) { return a->priority > b->priority; });

    // 阻断性确认/错误独占整个结果区上方；其余最多占 2 个槽位。
    const int limit = !active.empty() && active.front()->priority >= PendingConfirm
        ? 1 : kMaxVisible;
    // 只在可见性真正变化时调用 show()/hide()/raise()：每秒无条件 hide→show 会
    // 清掉焦点（确认条默认焦点在“取消”）、重置悬停态并触发整块布局失效。
    std::vector<QWidget *> visible;
    for (int i = 0; i < limit && i < static_cast<int>(active.size()); ++i) {
        visible.push_back(active[i]->widget);
    }
    for (auto &notice : m_notices) {
        QWidget *widget = notice.widget;
        if (widget == nullptr) {
            continue;
        }
        const bool shouldShow = std::find(visible.begin(), visible.end(), widget) != visible.end();
        if (shouldShow) {
            if (widget->isHidden()) {
                widget->show();
                widget->raise();
            }
        } else if (!widget->isHidden()) {
            widget->hide();
        }
    }
    const int hidden = static_cast<int>(active.size()) - limit;
    if (m_overflowLabel != nullptr) {
        m_overflowLabel->setVisible(hidden > 0);
        if (hidden > 0) {
            m_overflowLabel->setText(tr("还有 %1 条提醒（按优先级展示前 %2 条）")
                                         .arg(hidden).arg(limit));
        }
    }
}

} // namespace app
