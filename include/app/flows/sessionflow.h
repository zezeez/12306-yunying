#ifndef APP_UI_WIDGET_SESSIONFLOW_H
#define APP_UI_WIDGET_SESSIONFLOW_H

#include <QObject>
#include <QString>

#include "app/flows/flow_signals.h"

#include <functional>

namespace net { class NetworkExecutor; }
namespace core { struct FeedbackMessage; }
class ILoginService;

namespace app {

// 登录态：登录成功切到主界面、失效与注销后回到登录页。
// 登录页控件与确认框都属于 view：流程只发意图信号，状态迁移由回调继续。
class SessionFlow : public QObject
{
    Q_OBJECT

public:
    SessionFlow(net::NetworkExecutor *executor, ILoginService *login, QObject *parent = nullptr);
    // 抢票中注销要先确认；判定函数由主窗口注入，流程本身不认识抓票控制器。
    void setGrabActiveChecker(std::function<bool()> checker);

    // 主窗口启动时只调一次：建好登录页。是否弹出交给 getLoginConf 的回包决定。
    void setUp();

public slots:
    void showLogin();
    void logout();
    void onLoginSucceeded();
    void onLoginExpired();

signals:
    void loginStateChanged(bool isLogin);
    void statusMessage(const QString &message);
    // 登录页的显示由 view 决定；流程只说"该显示/隐藏"与"该初始化"。
    void loginPageSetUpRequested();
    void loginPageVisibilityRequested(bool show);
    // 注销前的确认：view 把用户选择通过 onYes 回传。
    void confirmationRequested(const QString &title, const QString &question,
                               FlowPromptStyle style, const FlowConfirmation &onYes);

private:
    void onLoginConfProbed(bool isLogin);
    // F29：探测失败只说明"没拿到结论"，提示文案与"未登录"分开。
    void onLoginProbeFailed(const core::FeedbackMessage &message);
    void onLogoutSucceeded();
    void showMainWindow();

    net::NetworkExecutor *m_executor = nullptr;
    ILoginService *m_login = nullptr;
    std::function<bool()> m_grabActive;
};

} // namespace app

#endif // APP_UI_WIDGET_SESSIONFLOW_H
