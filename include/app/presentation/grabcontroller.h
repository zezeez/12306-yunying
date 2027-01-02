#ifndef APP_UI_WIDGET_GRABCONTROLLER_H
#define APP_UI_WIDGET_GRABCONTROLLER_H

#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>

#include "app/flows/flow_signals.h"

#include <functional>
#include <utility>

class ConfigData;
namespace net { class NetworkExecutor; }
class IOrderFlowService;
class QTimer;
class SelectionModel;
namespace core { class LogBus; }

namespace app {

// 抢票的三个状态。
//
// 失效场景：这两件事挤在一个 bool 里（m_grabbing 同时表示「定时抢票已排队」和
// 「正在抓票」），状态机因此没法区分「到点触发」与「后台维护避让」：
// 维护避让定时器直接调 toggle，后台 tick 因此获得了「从停止翻成启动」的
// 能力——第一次触发是停止，4 小时后再次触发就变成了启动。
enum class GrabState {
    Idle,          // 未开始
    Pending,       // 定时抢票已排队：按钮显示「停止」，但查询条件仍可改
    Grabbing,      // 正在抓票
};

// 登录态不在抢票到点时阻断式探测：5 分钟保活定时器持续维护登录态，且下单/候补
// 流程的第一步（requestCheckUser / chechFace）会在登录失效时要求重新登录。
// 定时抢票额外在距开抢 2 分钟时预警式探测一次登录态，让用户在开抢前有时间补登录。


// 抢票状态机：开始/停止、定时抢票、各刷票模式的轮询间隔、维护窗口避让。
//
// 控制器不碰任何控件：入口是 toggle，界面通过信号更新按钮文案、进度条和
// 各面板的禁用状态。启动与停止各自是幂等入口（start/stop）：网络侧的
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
    GrabController(net::NetworkExecutor *executor, IOrderFlowService *orderFlow, const ConfigData *config, SelectionModel *selection,
                   core::LogBus *log, QObject *parent = nullptr);

    // 三态状态机：调用方按需要问「现在是什么状态」，不用自己猜。
    GrabState state() const { return m_state; }
    // 正在抓票（轮询中）。
    bool isGrabbing() const { return m_state == GrabState::Grabbing; }
    // 定时抢票已排队：还没开始抓，但已经进入抓票流程。
    bool isPending() const { return m_state == GrabState::Pending; }
    // 抓票已启动（含排队）：界面据此进入/退出抓票模式。
    bool isActive() const { return m_state != GrabState::Idle; }
    // 本轮算出的轮询间隔（ms）：窗口据此收紧余票查询的空闲传输超时。
    int currentIntervalMs() const { return m_interval; }
    // 真实轮询节拍文案（随机间隔显示区间，固定间隔按单调计时器取剩余约数）。
    QString nextPollText() const;
    // 定时到点进入抢票前的完整选择校验，与手动 start 共用同一口径。
    bool validateSelection(QStringList *missingFields = nullptr, QString *message = nullptr) const;
    // 定时排队的目标时刻与剩余秒数，供横幅显示倒计时（Idle 返回空/0）。
    QDateTime pendingTarget() const;
    int pendingRemainingSecs() const;
    // 余票/票价是界面状态，不再从配置模型读取；由主窗口注入当前值。
    void setShowPriceProvider(std::function<bool()> provider) { m_showPriceProvider = std::move(provider); }
    // 平均时延 RTT（ms，<=0 表示尚无采样）：供定时抢票优化计算提前量。
    void setAverageRttProvider(std::function<int()> provider)
    {
        m_averageRttProvider = std::move(provider);
    }
    // 定时抢票首轮提前查询是否已发出、尚未结算；用于判定未开售补查仅作用于这一轮。
    bool isEarlyFirstQueryPending() const { return m_earlyFirstQueryPending; }
    // 首轮提前查询的回包事实：尚未开售时立即发出下一次查询（只补一次）。
    void noteEarlyQueryNotOnSale(bool notOnSale);

    // 轮次失效回调。抓票停止时必须让在途查询轮次失效（推进代次 + cancel），
    // 否则迟到回包 generation 仍相等，会按已冻结的 wantTicket 重新下单/进候补。
    // 由 MainWindow 接到 QuerySessionController::stopRound。测试可注入计数器断言调用。
    using RoundStopper = std::function<void()>;
    void setRoundStopper(RoundStopper stopper) { m_roundStopper = std::move(stopper); }

    // 确认条被覆盖/隐藏（如查询失败弹 inline error）时，由 MainWindow
    // 调用本方法结算挂起的确认（状态回 Idle），使下次 start 能重新弹框。
    void rejectPendingConfirmation();
    bool confirmationPending() const { return m_confirmation == ConfirmationState::Pending; }

public slots:
    // 界面入口：现在是空闲就开始，否则就是停。
    void toggle();
    // 幂等入口：网络侧的成功/失效事件只表达“该停止了”，不能靠 toggle
    // 去猜界面当前状态（QueuedConnection 排队期间用户可能已经手动切换）。
    void stopGrab();
    void startGrab();
    // 本轮查询已结算（成功/失败/超时/订单忙解除）：按"发起到发起 ≥ 间隔"
    // 的防封节奏重排下一拍，避免固定节拍在慢回包时整拍作废。
    void onRoundFinished();

signals:
    // 真正进入/退出抓票：界面据此禁用查询行、禁用备注按钮、切换表格右键菜单。
    void grabStateChanged(bool active);
    // 定时抢票已排队（按钮显示“停止”，但查询条件仍可改）。
    void pendingStateChanged(bool pending);
    // 定时排队到点、真正进入抓票前发出：界面可重新校验站名/条件，
    // 若回调里调用 stopGrab 取消，控制器据此中止进入抓票。
    void beforeGrabEntered();
    // 维护时段自动让位（或当前正处于维护窗口）：给出可见原因，不能只回到空闲。
    void maintenanceStopped(const QString &reason);
    // 到点该发一次查询请求。
    void queryDue();
    // 开售前预热到 kyfw 的连接（由界面经 NetworkExecutor 投递到网络线程）。
    void preconnectTicketHostRequested();
    // 定时抢票距开抢 2 分钟时发一次登录态预警探测（由界面投递到网络线程；
    // 不阻塞到点进入抓票，结果沿用登录页/状态栏的既有事实链路）。
    void preGrabLoginCheckRequested();
    // 开始抓票前的确认：只把文案与回传回调交给 view，控制器不弹框。
    void confirmationRequested(const QString &title, const QString &question,
                               FlowPromptStyle style, const FlowConfirmation &onYes);
    // 抓票期间把票价显示切回余票。
    void switchPriceDisplayRequested();
    // 启动前校验未通过：field 是 from/to/passenger/train/seat，界面据此聚焦并高亮。
    void validationFailed(const QString &field, const QString &message);
    // 一次收集全部缺失项。fields 是 from/to/passenger/train/seat 的子集，
    // 界面据此一次性标红所有缺项；message 已含"还差 N 项"的完整说明。
    void validationFailedMulti(const QStringList &fields, const QString &message);
    // 确认条挂起期间重复点击「开始抢票」时给出可见提示，不再静默 return。
    void confirmationPendingNotice();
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
    // 把这一轮的选择一次性投递给网络线程：乘车人、席别与车次必须是同一份。
    void publishSelectionSnapshot();
    // 轮询计时器到点：按当前刷票模式算间隔并发一次查询。
    void doGrabTicket();
    // 按单调时钟剩余时间分段安排定时器；每段不超过 1 秒，用于及时发现系统时钟跳变。
    void armFixedTimer();
    // 系统时钟跳变或墙钟到点后，以新的剩余毫秒数重置单调计时锚点。
    void reanchorPendingWait(const QDateTime &now, qint64 remainingMs);
    // 进入开售前预热窗口时只发一次预热请求。
    void maybeRequestPendingPrewarm(qint64 remainingMs);
    // 距开抢不足 2 分钟时只发一次登录态预警探测；墙钟后拨推远目标可重发。
    void maybeRequestPendingLoginCheck(qint64 remainingMs);
    // 把等待窗口内的预热与登录预警合并到同一处调用。
    void armPendingWindowChecks(qint64 remainingMs);
    // 当前平均 RTT 与定时抢票优化求出的提前量（ms，0 表示不提前）。
    int averageRttMs() const;
    qint64 fixedTimeOptimizeLeadMs(int rttMs) const;
    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;
    // 返回 true 表示已安排维护避让定时器、可以进入抢票；
    // 返回 false 表示正处于维护窗口且本轮已停表，调用方必须早退。
    bool scheduleMaintenanceGuard();
    QString grabPromptHtml() const;

    net::NetworkExecutor *m_executor = nullptr;

    // 日志总线：提示统一从这里出去，控制器不再自己声明 logMessage 信号。
    core::LogBus *m_log = nullptr;

    IOrderFlowService *m_orderFlow = nullptr;
    const ConfigData *m_config = nullptr;
    SelectionModel *m_selection = nullptr;

    QTimer *m_queryTimer = nullptr;
    QTimer *m_fixedTimer = nullptr;
    QTimer *m_progressTimer = nullptr;
    QTimer *m_skipMaintenanceTimer = nullptr;

    // 抢票的三个状态：空闲 / 定时排队 / 正在抓。
    GrabState m_state = GrabState::Idle;
    QDateTime m_pendingTarget;     // 定时排队的目标开抢时刻（横幅展示用）
    QDateTime m_pendingTriggerAt;  // 实际触发时刻：目标时刻 - RTT 优化提前量
    // 定时排队用单调时钟计时（避免墙钟跳变造成提前/延后唤醒），并记录
    // 锚点时刻的墙钟用于检测校时跳变后按目标墙钟重排。
    QElapsedTimer m_pendingClock;
    qint64 m_pendingRemainingMs = 0;
    QDateTime m_pendingWallAnchor;
    bool m_pendingPrewarmed = false;
    bool m_pendingLoginChecked = false;   // 本轮定时抢票是否已做过开抢前 2 分钟登录预警
    qint64 m_fixedTimeLeadMs = 0;         // 本轮定时抢票按平均 RTT 提前的毫秒数
    bool m_earlyFirstQueryPending = false; // 首轮提前查询在途
    bool m_earlyRetryRequested = false;    // 首轮未开售：请求立即补查一次
    bool m_earlyRetryUsed = false;         // 本轮补查机会只给一次
    // 确认条状态机，取代裸布尔。任何覆盖/隐藏确认条的路径都必须
    // 把 Pending 结算为 Accepted/Rejected（并回调 onNo），避免标志永久悬挂。
    enum class ConfirmationState { Idle, Pending, Accepted, Rejected };
    ConfirmationState m_confirmation = ConfirmationState::Idle;
    // 轮次失效回调（见 setRoundStopper）。
    RoundStopper m_roundStopper;
    int m_interval = 0;
    // 完成驱动排程：每拍记录发起时刻；m_queryTimer 是兜底节拍，正常由
    // onRoundFinished 在回包/超时结算后按剩余等待重排下一拍。
    QElapsedTimer m_roundClock;
    bool m_roundAwaitingFinish = false;
    quint64 m_roundSeq = 0;
    // 高频模式的本轮计数：只影响本次抢票的轮询间隔，绝不写回用户配置。
    int m_fastIntervalRounds = 0;
    bool m_fastIntervalFallbackNotified = false;
    std::function<bool()> m_showPriceProvider;
    std::function<int()> m_averageRttProvider;
};

} // namespace app

#endif // APP_UI_WIDGET_GRABCONTROLLER_H
