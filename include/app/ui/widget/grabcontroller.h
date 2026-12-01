#ifndef APP_UI_WIDGET_GRABCONTROLLER_H
#define APP_UI_WIDGET_GRABCONTROLLER_H

#include <QObject>
#include <QString>

class ConfigData;
namespace net { class NetworkExecutor; }
class ILoginService;
class IOrderFlowService;
class QTimer;
class QWidget;
class SettingDialog;
class SelectionModel;

namespace app {

// 抢票状态机：开始/停止、定时抢票、各刷票模式的轮询间隔、维护窗口避让。
//
// 控制器不碰任何控件：入口是 toggle()，界面通过信号更新按钮文案、进度条和
// 各面板的禁用状态。原有的 -Werror 构建里漏掉成员会立刻编译失败，因此这里
// 刻意不保留任何“顺手改控件”的后门。
class GrabController : public QObject
{
    Q_OBJECT
public:
    GrabController(net::NetworkExecutor *executor, ILoginService *login, IOrderFlowService *orderFlow, ConfigData *config, SelectionModel *selection,
                   SettingDialog *settings, QWidget *dialogParent,
                   QObject *parent = nullptr);

    bool isGrabbing() const { return m_grabbing; }

public slots:
    void toggle();

signals:
    // 真正进入/退出抓票：界面据此禁用查询行、禁用备注按钮、切换表格右键菜单。
    void grabStateChanged(bool active);
    // 定时抢票已排队（按钮显示“停止”，但查询条件仍可改）。
    void pendingStateChanged(bool pending);
    // 到点该发一次查询请求。
    void queryDue();
    void logMessage(const QString &message);
    // 抓票期间把票价显示切回余票。
    void switchPriceDisplayRequested();
    void progressMaximumChanged(int maximum);
    void progressResetRequested();
    void progressStepRequested(int step);

private:
    void enterGrabMode();
    void exitGrabMode();
    void prepareGrabTicket(bool status);
    void doGrabTicket();
    bool promptBeforeStartGrab();
    void scheduleMaintenanceGuard();
    QString grabPromptHtml() const;

    net::NetworkExecutor *m_executor = nullptr;

    ILoginService *m_login = nullptr;

    IOrderFlowService *m_orderFlow = nullptr;
    ConfigData *m_config = nullptr;
    SelectionModel *m_selection = nullptr;
    SettingDialog *m_settings = nullptr;
    QWidget *m_dialogParent = nullptr;

    QTimer *m_queryTimer = nullptr;
    QTimer *m_fixedTimer = nullptr;
    QTimer *m_progressTimer = nullptr;
    QTimer *m_skipMaintenanceTimer = nullptr;

    bool m_grabbing = false;
    int m_interval = 0;
    int m_fixedModeEntries = 0;
};

} // namespace app

#endif // APP_UI_WIDGET_GRABCONTROLLER_H
