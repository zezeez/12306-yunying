#include "app/shell/appcontroller.h"

#include "app/services/notificationservice.h"
#include "net/contracts/ipassengerservice.h"
#include "app/presentation/grabcontroller.h"
#include "app/presentation/musiccontroller.h"
#include "core/config/appconfig.h"
#include "core/protocol/http_reply.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/isupportservice.h"
#include "net/contracts/iorderflowservice.h"
#include "net/transport/networkexecutor.h"

namespace app {
namespace {

// N33/M13：失败类别到界面严重程度的映射。纯函数，便于门禁与单测锁定，
// 界面不再靠中文文案猜严重程度。
// flowTerminated(Failed) 已是终态事实：会话失效与业务拒绝同样必须按 Error
// 落常驻失败提示（仅 4 秒 toast 会让未盯着屏幕的用户完全错过失败原因）。
core::FeedbackSeverity severityOf(core::FailureCategory category)
{
    switch (category) {
    case core::FailureCategory::SessionExpired:
    case core::FailureCategory::BusinessRejected:
    case core::FailureCategory::Transient:
    case core::FailureCategory::Protocol:
    case core::FailureCategory::Fatal:
        return core::FeedbackSeverity::Error;
    case core::FailureCategory::None:
    default:
        return core::FeedbackSeverity::Info;
    }
}

} // namespace

AppController::AppController(ILoginService *login, IQueryService *query,
                             IPassengerService *passenger,
                             IOrderFlowService *orderFlow, ISupportService *support,
                             GrabController *grab, MusicController *music,
                             NotificationService *notifications, const ConfigData *config,
                             net::NetworkExecutor *executor, QObject *parent)
    : QObject(parent)
    , m_login(login)
    , m_query(query)
    , m_passenger(passenger)
    , m_orderFlow(orderFlow)
    , m_support(support)
    , m_grab(grab)
    , m_music(music)
    , m_notifications(notifications)
    , m_config(config)
    , m_executor(executor)
{
    // N28：注销/登录失效是完整会话拆卸点——停抓票定时器、停订单与候补流程。
    // 这些都是幂等入口，重复触发安全；SessionData 的清理在 net 域 LoginClient
    // 的 logout()/reportSessionLost() 里完成（网络线程独占）。
    //
    // R2-P0-01：stopTicketFlows() 是网络域入口，首行 requireNetworkThread 在 debug
    // 下断言中止、release 下静默丢弃。本 lambda 由 loginStateLost/logoutSucceeded
    // 经 AutoConnection（收发跨线程→Queued）投递到 GUI 线程执行，因此必须把网络域
    // 调用再经 executor->post() 投回网络线程，禁止在 GUI 线程直调。
    auto teardownSession = [this]() {
        m_grab->stopGrab();
        if (m_executor != nullptr) {
            m_executor->post([orderFlow = m_orderFlow]() { orderFlow->stopTicketFlows(); });
        }
    };
    connect(m_login, &ILoginService::loginStateLost, this, teardownSession,
            Qt::QueuedConnection);
    connect(m_login, &ILoginService::logoutSucceeded, this, teardownSession,
            Qt::QueuedConnection);
    if (m_passenger != nullptr) {
    connect(m_passenger, &IPassengerService::sessionExpired, this, [this]() {
        m_grab->stopGrab();
        // L49：乘车人刷新等查询侧发现登录失效时，除停抓票外还要清登录会话并广播
        // loginStateLost，让 SessionFlow 把登录按钮从“注销”切回未登录态。
        // reportSessionLost() 有 requireNetworkThread 守卫，必须经 executor 投回网络线程。
        if (m_executor != nullptr && m_login != nullptr) {
            m_executor->post([login = m_login]() { login->reportSessionLost(); });
        }
    });
    }
    // 终态事实是唯一的失败入口：订单或候补走到失败终态时各发一次，
    // 失败原因（会话失效/瞬时/业务拒绝/协议错误）由 net 层带出来。
    // 以前失败信号散落在各个回包解析里，候补侧更是完全没有，
    // 于是人证核验未通过、排队超过余票、重试预算耗尽这些路径
    // 都不通知界面，界面继续抓票。
    connect(m_orderFlow, &IOrderFlowService::flowTerminated, this,
            [this](const core::orderflow::FlowTermination &termination) {
                if (termination.outcome != core::orderflow::FlowOutcome::Failed) {
                    return;
                }
                // N33：category/detail 必须有 app 消费者。失败原因按类别分级后
                // 发给 MainWindow，统一落到 toast、日志与状态栏；这里不直接碰 UI，
                // 仍然只做「事实 → 界面动作」的翻译。
                if (!termination.detail.isEmpty()) {
                    core::FeedbackMessage feedback;
                    feedback.text = termination.detail;
                    feedback.severity = severityOf(termination.category);
                    feedback.category = termination.category;
                    // M4：混合模式下候补失败但抓票仍在继续时，不作为终态失败置位，
                    // 界面只提示「候补本轮已跳过」，避免红字「抢票失败」与「抢票中」并存。
                    const bool grabStillRunning = termination.kind == core::orderflow::FlowKind::Candidate
                        && (!termination.config || !termination.config->candidateSetting.onlyCandidate)
                        && m_grab->isActive();
                    feedback.nonBlocking = grabStillRunning;
                    Q_EMIT flowFailed(feedback);
                }
                if (termination.kind == core::orderflow::FlowKind::Order) {
                    m_grab->stopGrab();
                    return;
                }
                // N33：候补失败要不要停抓票，读终止事实自带的本轮冻结快照，
                // 不读 m_config 这个可被用户中途改写的实时配置。快照缺失属于
                // 异常路径，保守停抓票，避免「按新配置继续刷与本轮无关的车次」。
                const bool onlyCandidate = termination.config
                    ? termination.config->candidateSetting.onlyCandidate
                    : true;
                if (onlyCandidate) {
                    m_grab->stopGrab();
                }
            });
    connect(m_orderFlow, &IOrderFlowService::orderSucceeded, this, [this]() {
        m_grab->stopGrab();
        if (m_config->generalSetting.playMusic) {
            m_music->playMusic();
        }
    });
    // 新一轮抓票开始：清掉上一轮的候补成功标志，使候补分析重新可用。
    // 只在进入抓取(true)时复位，停止/排队不变，避免候补刚兑现就被停表清掉。
    connect(m_grab, &GrabController::grabStateChanged, this, [this](bool active) {
        if (active) {
            m_candidateSucceeded = false;
        }
    });
    // R2-L2：混合模式遇到「已有待支付候补订单」是稳定状态，本次会话内不再
    // 尝试候补；新一轮抓票由上面的 grabStateChanged(true) 复位。
    connect(m_orderFlow, &IOrderFlowService::candidateBlocked, this,
            [this]() { m_candidateSucceeded = true; });
    // H6：只候补模式遇「已有待支付候补订单」时给出常驻横幅与支付引导；
    // 不播成功提示音（没有新兑现），但必须让用户看见那笔待支付单。
    connect(m_orderFlow, &IOrderFlowService::existingPendingCandidateOrder, this, [this]() {
        Q_EMIT pendingCandidateOrderExists();
        Q_EMIT userNotice(core::FeedbackMessage{
            tr("您已有待支付候补订单，请在 30 分钟内完成支付"),
            core::FeedbackSeverity::Warning, false});
    }, Qt::QueuedConnection);
    connect(m_orderFlow, &IOrderFlowService::candidateFinished, this,
            [this](bool succeeded, bool onlyCandidate) {
                // 候补兑现即拿到票：本次会话后续查询结果不再进入候补分析，
                // 否则会重新 candidateEntry 下第二笔候补单。只候补模式会停抓票，
                // 混合模式靠这个标志让查询组装处关闭 wantCandidate。
                if (succeeded) {
                    m_candidateSucceeded = true;
                }
                // 候补结束（成功或失败）都不改「候补购票」配置：那是用户的持久
                // 选择，清掉会导致下次启动候补设置丢失。防重复候补由上面的
                // m_candidateSucceeded 运行时标志负责，无需回写配置。
                // 混合模式下候补兑现同样是拿到票，提示音不能只对"只候补"生效。
                if (succeeded && m_config->generalSetting.playMusic) {
                    m_music->playMusic();
                }
                if (onlyCandidate) {
                    m_grab->stopGrab();
                }
            });
    // net 只给出票事实；文案、HTML 与渠道由 app 层的通知服务决定。
    connect(m_orderFlow, &IOrderFlowService::ticketedNoticeReady,
            m_notifications, &NotificationService::sendTicketedNotification, Qt::QueuedConnection);
    // 同一事实再转发给主窗口显示常驻成功横幅（4 秒 toast 不足以承载支付引导）。
    connect(m_orderFlow, &IOrderFlowService::ticketedNoticeReady,
            this, &AppController::ticketedReady, Qt::QueuedConnection);
    connect(m_orderFlow, &IOrderFlowService::trainFrozen, this,
            [this](const QString &trainLabel, int seconds) {
                Q_EMIT frozenTrainNotice(trainLabel, seconds);
                Q_EMIT userNotice(core::FeedbackMessage{
                    tr("车次 %1 提交失败，已冻结 %2 秒").arg(trainLabel).arg(seconds),
                    core::FeedbackSeverity::Warning, false});
            }, Qt::QueuedConnection);
    connect(m_orderFlow, &IOrderFlowService::seatSelectionNotice, this,
            [this](const QString &message) {
                emit userNotice(core::FeedbackMessage{message, core::FeedbackSeverity::Info, false});
            }, Qt::QueuedConnection);
}

} // namespace app
