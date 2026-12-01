#ifndef APP_UI_WIDGET_SESSIONFLOW_H
#define APP_UI_WIDGET_SESSIONFLOW_H

#include <QObject>
#include <QString>

#include <functional>

namespace net { class NetworkExecutor; }
class NetEvents;
class ILoginService;
class ConfigData;
class QWidget;
class LoginDialog;

namespace app {

// 登录态：二维码/账号登录成功后切到主界面、登录失效与注销后回到登录页，
// 「登录按钮状态」和状态栏文案用信号抛给界面，不再由流程直接改控件。
class SessionFlow : public QObject
{
    Q_OBJECT

public:
    SessionFlow(net::NetworkExecutor *executor, NetEvents *events, ILoginService *login, ConfigData *config, QWidget *dialogParent, QObject *parent = nullptr);
    // 抢票中注销要先确认；判定函数由主窗口注入，流程本身不认识抓票控制器。
    void setGrabActiveChecker(std::function<bool()> checker);

    LoginDialog *dialog() const;
    // 主窗口启动时只调一次：恢复上次的登录方式与账号。
    void setUp();

public slots:
    void showLogin();
    void logout();
    void onLoginSucceeded();
    void onLoginExpired();

signals:
    void loginStateChanged(bool isLogin);
    void statusMessage(const QString &message);

private:
    void onLogoutSucceeded();
    void showMainWindow();

    net::NetworkExecutor *m_executor = nullptr;

    NetEvents *m_events = nullptr;

    ILoginService *m_login = nullptr;
    QWidget *m_dialogParent = nullptr;
    LoginDialog *m_dialog = nullptr;
    std::function<bool()> m_grabActive;
};

} // namespace app

#endif // APP_UI_WIDGET_SESSIONFLOW_H
