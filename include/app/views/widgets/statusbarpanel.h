#ifndef APP_UI_WIDGET_STATUSBARPANEL_H
#define APP_UI_WIDGET_STATUSBARPANEL_H

#include <QObject>
#include <QString>

class QLabel;
class QProgressBar;
class QPushButton;
class QStatusBar;

// 状态栏区域：登录按钮、下一轮请求进度、网络质量。
// 只负责渲染，不发起登录/注销；按钮按下时发信号，由主窗口决定做什么。
class StatusBarPanel : public QObject
{
    Q_OBJECT

public:
    explicit StatusBarPanel(QStatusBar *bar, QObject *parent = nullptr);

    // 登录按钮由调用方放进自己的布局，所有权随之转移。
    QPushButton *loginButton() const { return m_loginButton; }

    // I84：登录态同时展示实际有值的账号（扫码/短信路径可能没有 userName）。
    void setLoginState(bool isLogin, const QString &account = QString());
    // ms == -1 表示网络中断。
    void setNetQuality(int ms);
    void showMessage(const QString &message);
    // 常驻流程状态：空闲 / 查询中 / 抢票中 / 提交中 / 已暂停；
    // tone 取 error / success / busy，驱动 QSS 语义着色。
    void setFlowState(const QString &state, const QString &tone = QString());
    // I84：CDN 直连/启用节点摘要常驻状态栏。
    void setCdnInfo(const QString &info);
    void setProgressVisible(bool visible);

    void setProgressMaximum(int maximum);
    void resetProgress();
    void advanceProgress(int increment);

signals:
    void loginRequested();
    void logoutRequested();

private:
    QStatusBar *m_bar = nullptr;
    QPushButton *m_loginButton = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_stateLabel = nullptr;
    QLabel *m_qualityLabel = nullptr;
    QLabel *m_qualityDescLabel = nullptr;
    QLabel *m_accountLabel = nullptr;
    QLabel *m_cdnInfoLabel = nullptr;
    bool m_loggedIn = false;
    int m_lastQuality = -1;  // 上次渲染的档位，避免同一档位反复加载图标
};

#endif // APP_UI_WIDGET_STATUSBARPANEL_H
