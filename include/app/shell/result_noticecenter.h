#ifndef APP_SHELL_RESULT_NOTICECENTER_H
#define APP_SHELL_RESULT_NOTICECENTER_H

#include <QObject>
#include <functional>
#include <vector>

class QLabel;
class QWidget;

namespace app {

// 结果区通知中心（UI-1）：把原来各自 show/hide 的横幅收口为统一的优先级通知栈。
//
// 同一时刻最多显示 2 条；出现阻断性确认/错误时只显示最高优先级那一条。
// 每条通知带 active 状态、可选 TTL 与可选动态有效条件；折叠的条数在
// 「还有 N 条提醒」标签中呈现，避免横幅叠加把车次表压扁。
class ResultNoticeCenter : public QObject
{
    Q_OBJECT
public:
    enum Priority {
        Blocking = 100,
        PendingConfirm = 90,
        GrabRunning = 80,
        SuccessOrPendingPay = 70,
        Abort = 60,
        Frozen = 50,
        HistoryHint = 30
    };

    explicit ResultNoticeCenter(QLabel *overflowLabel = nullptr, QObject *parent = nullptr);

    void registerNotice(QWidget *widget, int priority, std::function<bool()> isActive = {});
    void setActive(QWidget *widget, bool active);
    bool isActive(QWidget *widget) const;
    // 有界生命周期：超时自动收起（毫秒；<=0 表示不过期）。
    void setTtl(QWidget *widget, qint64 ttlMs);
    // 每帧/每秒重算：刷新动态有效条件、TTL 与冻结剩余秒数文案。
    void refresh();

    static constexpr int kMaxVisible = 2;

private:
    struct Notice
    {
        QWidget *widget = nullptr;
        int priority = 0;
        bool active = false;
        qint64 expiresAtMs = 0; // 0 = 不过期
        std::function<bool()> isActive;
    };

    QLabel *m_overflowLabel = nullptr;
    std::vector<Notice> m_notices;
};

} // namespace app

#endif // APP_SHELL_RESULT_NOTICECENTER_H
