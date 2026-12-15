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
namespace core { class LogBus; struct FeedbackMessage; }

namespace app {

// 抢票的三个状态。
//
// 以前这两件事挤在一个 bool 里（m_grabbing 同时表示「定时抢票已排队」和
// 「正在抓票」），状态机因此没法区分「到点触发」与「后台维护避让」：
// 维护避让定时器直接调 toggle()，后台 tick 因此获得了「从停止翻成启动」的
// 能力——第一次触发是停止，4 小时后再次触发就变成了启动。
enum class GrabState {
    Idle,          // 未开始
    Pending,       // 定时抢票已排队：按钮显示「停止」，但查询条件仍可改
    WaitingLogin,  // 到点/确认后先探测登录态，确认可登录才抓票（fail-closed）
    Grabbing,      // 正在抓票
};

// 抢票状态机：开始/停止、定时抢票、各刷票模式的轮询间隔、维护窗口避让。
//
// 控制器不碰任何控件：入口是 toggle()，界面通过信号更新按钮文案、进度条和
// 各面板的禁用状态。启动与停止各自是幂等入口（start()/stop()）：网络侧的
// 成功/失效事件、维护避让定时器都只调它们，不会把状态反向翻转。
class GrabController : public QObject
{
    Q_OBJECT
public:
    // 轮询节奏只读 ConfigData::grabSetting.grabMode；不接收设置对话框，
    // 因此没有“替用户改模式”的通道。
    //
    // log 是日志总线：控制器不再自己声明 logMessage 信号，所有提示统一
    // 走 core::LogBus，日志只有一个出口（见 ARCHITECTURE.md）。
    GrabController(net::NetworkExecutor *executor, ILoginService *login, IOrderFlowService *orderFlow, const ConfigData *config, SelectionModel *selection,
                   core::LogBus *log, QObject *parent = nullptr);

    // 三态状态机：调用方按需要问「现在是什么状态」，不用自己猜。
    GrabState state() const { return m_state; }
    // 正在抓票（轮询中）。
    bool isGrabbing() const { return m_state == GrabState::Grabbing; }
    // 定时抢票已排队：还没开始抓，但已经进入抓票流程。
    bool isPending() const { return m_state == GrabState::Pending; }
    // 抓票已启动（含排队与登录探测）：界面据此进入/退出抓票模式。
    bool isActive() const { return m_state != GrabState::Idle; }
    // 余票/票价是界面状态，不再从配置模型读取；由主窗口注入当前值。
    void setShowPriceProvider(std::function<bool()> provider) { m_showPriceProvider = std::move(provider); }

    // P1-1：轮次失效回调。抓票停止时必须让在途查询轮次失效（推进代次 + cancel），
    // 否则迟到回包 generation 仍相等，会按已冻结的 wantTicket 重新下单/进候补。
    // 由 MainWindow 接到 QuerySessionController::stopRound()。测试可注入计数器断言调用。
    using RoundStopper = std::function<void()>;
    void setRoundStopper(RoundStopper stopper) { m_roundStopper = std::move(stopper); }

    // P1-4：确认条被覆盖/隐藏（如查询失败弹 inline error）时，由 MainWindow
    // 调用本方法结算挂起的确认（状态回 Idle），使下次 start() 能重新弹框。
    void rejectPendingConfirmation();
    bool confirmationPending() const { return m_confirmation == ConfirmationState::Pending; }

    // A3：登录探测看门狗超时（毫秒）。默认 10s；测试可缩短以免拖慢套件。
    void setLoginProbeTimeoutMs(int ms);

public slots:
    // 界面入口：现在是空闲就开始，否则就是停。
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
    // 开始抓票前的确认：只把文案与回传回调交给 view，控制器不弹框。
    void confirmationRequested(const QString &title, const QString &question,
                               FlowPromptStyle style, const FlowConfirmation &onYes);
    // 抓票期间把票价显示切回余票。
    void switchPriceDisplayRequested();
    // 启动前的登录探测失败：抢票没有开始，需要用户先登录。
    void loginRequired();
    // 启动前校验未通过：field 是 from/to/passenger/train/seat，界面据此聚焦并高亮。
    void validationFailed(const QString &field, const QString &message);
    void progressMaximumChanged(int maximum);
    void progressResetRequested();
    void progressStepRequested(int step);

private:
    // 幂等的启动/停止：重复调用不会翻转状态，也不会重复弹确认框。
    void start();
    void stop();
    void enterGrabMode();
    void exitGrabMode();
    // 定时抢票排队：返回 true 表示已进入排队（Pending），false 表示直接开抓。
    bool scheduleFixedTime();
    void startAfterConfirmation();
    // 普通启动与定时到点共用的 preflight：先探测登录态，确认已登录再抓票。
    void beginGrabWithLoginProbe();
    void onLoginConfProbed(bool isLogin);
    // F29：探测失败（HTTP/空数据）不是"未登录"，只脱离等待并提示重试。
    void onLoginProbeFailed(const core::FeedbackMessage &message);
    // A3：登录探测被状态机拒绝时的即时处理（脱离 WaitingLogin）。
    void onLoginProbeRejected();
    // A3：登录探测 10s 超时兜底；超时后状态回 Idle，迟到回包按状态隔离丢弃。
    void onLoginProbeTimeout();
    // 把这一轮的选择一次性投递给网络线程：乘车人、席别与车次必须是同一份。
    void publishSelectionSnapshot();
    // 轮询计时器到点：按当前刷票模式算间隔并发一次查询。
    void doGrabTicket();
    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;
    void scheduleMaintenanceGuard();
    QString grabPromptHtml() const;

    net::NetworkExecutor *m_executor = nullptr;

    ILoginService *m_login = nullptr;

    // 日志总线：提示统一从这里出去，控制器不再自己声明 logMessage 信号。
    core::LogBus *m_log = nullptr;

    IOrderFlowService *m_orderFlow = nullptr;
    const ConfigData *m_config = nullptr;
    SelectionModel *m_selection = nullptr;

    QTimer *m_queryTimer = nullptr;
    QTimer *m_fixedTimer = nullptr;
    QTimer *m_progressTimer = nullptr;
    QTimer *m_skipMaintenanceTimer = nullptr;
    // A3：登录探测的超时兜底定时器（单次触发）。代次由 WaitingLogin 状态本身
    // 承担：超时后回 Idle，迟到回包在 onLoginConfProbed 处因状态不符被丢弃。
    QTimer *m_loginProbeTimer = nullptr;

    // 抢票的三个状态：空闲 / 定时排队 / 正在抓。
    GrabState m_state = GrabState::Idle;
    // P1-4：确认条状态机，取代原来的裸布尔。任何覆盖/隐藏确认条的路径都必须
    // 把 Pending 结算为 Accepted/Rejected（并回调 onNo），避免标志永久悬挂。
    enum class ConfirmationState { Idle, Pending, Accepted, Rejected };
    ConfirmationState m_confirmation = ConfirmationState::Idle;
    // P1-1：轮次失效回调（见 setRoundStopper）。
    RoundStopper m_roundStopper;
    int m_interval = 0;
    // 高频模式的本轮计数：只影响本次抢票的轮询间隔，绝不写回用户配置。
    int m_fastIntervalRounds = 0;
    bool m_fastIntervalFallbackNotified = false;
    std::function<bool()> m_showPriceProvider;
};

} // namespace app

#endif // APP_UI_WIDGET_GRABCONTROLLER_H
