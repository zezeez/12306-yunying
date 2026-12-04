#ifndef APP_UI_WIDGET_GRABCONTROLLER_H
#define APP_UI_WIDGET_GRABCONTROLLER_H

#include <QObject>
#include <QString>

#include "app/flows/flow_signals.h"

#include <functional>
#include <utility>

class ConfigData;
namespace net { class NetworkExecutor; }
class ILoginService;
class IOrderFlowService;
class QTimer;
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
    // 轮询节奏只读 ConfigData::grabSetting.grabMode；不接收设置对话框，
    // 因此没有“替用户改模式”的通道。
    GrabController(net::NetworkExecutor *executor, ILoginService *login, IOrderFlowService *orderFlow, ConfigData *config, SelectionModel *selection,
                   QObject *parent = nullptr);

    bool isGrabbing() const { return m_grabbing; }
    // 余票/票价是界面状态，不再从配置模型读取；由主窗口注入当前值。
    void setShowPriceProvider(std::function<bool()> provider) { m_showPriceProvider = std::move(provider); }

public slots:
    void toggle();
    // 幂等入口：网络侧的成功/失效事件只表达“该停止了”，不能靠 toggle
    // 去猜界面当前状态（QueuedConnection 排队期间用户可能已经手动切换）。
    void stopGrab();
    void startGrab();

signals:
    // 真正进入/退出抓票：界面据此禁用查询行、禁用备注按钮、切换表格右键菜单。
    void grabStateChanged(bool active);
    // 定时抢票已排队（按钮显示“停止”，但查询条件仍可改）。
    void pendingStateChanged(bool pending);
    // 到点该发一次查询请求。
    void queryDue();
    void logMessage(const QString &message);
    // 开始抓票前的确认：只把文案与回传回调交给 view，控制器不弹框。
    void confirmationRequested(const QString &title, const QString &question,
                               FlowPromptStyle style, const FlowConfirmation &onYes);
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
    void startAfterConfirmation();
    void scheduleMaintenanceGuard();
    QString grabPromptHtml() const;

    net::NetworkExecutor *m_executor = nullptr;

    ILoginService *m_login = nullptr;

    IOrderFlowService *m_orderFlow = nullptr;
    ConfigData *m_config = nullptr;
    SelectionModel *m_selection = nullptr;

    QTimer *m_queryTimer = nullptr;
    QTimer *m_fixedTimer = nullptr;
    QTimer *m_progressTimer = nullptr;
    QTimer *m_skipMaintenanceTimer = nullptr;

    bool m_grabbing = false;
    // 确认框弹起期间不重复提问；回调回来后统一从 startAfterConfirmation() 继续。
    bool m_startConfirmationPending = false;
    int m_interval = 0;
    // 高频模式的本轮计数：只影响本次抢票的轮询间隔，绝不写回用户配置。
    int m_fastIntervalRounds = 0;
    bool m_fastIntervalFallbackNotified = false;
    std::function<bool()> m_showPriceProvider;
};

} // namespace app

#endif // APP_UI_WIDGET_GRABCONTROLLER_H
