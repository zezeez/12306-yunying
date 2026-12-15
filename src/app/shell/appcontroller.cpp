#include "app/shell/appcontroller.h"

#include "app/services/notificationservice.h"
#include "app/presentation/grabcontroller.h"
#include "app/presentation/musiccontroller.h"
#include "core/config/appconfig.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/isupportservice.h"
#include "net/contracts/iorderflowservice.h"

namespace app {

AppController::AppController(ILoginService *login, IQueryService *query,
                             IOrderFlowService *orderFlow, ISupportService *support,
                             GrabController *grab, MusicController *music,
                             NotificationService *notifications, const ConfigData *config,
                             QObject *parent)
    : QObject(parent)
    , m_login(login)
    , m_query(query)
    , m_orderFlow(orderFlow)
    , m_support(support)
    , m_grab(grab)
    , m_music(music)
    , m_notifications(notifications)
    , m_config(config)
{
    // N28：注销/登录失效是完整会话拆卸点——停抓票定时器、停订单与候补流程。
    // 这些都是幂等入口，重复触发安全；SessionData 的清理在 net 域 LoginClient
    // 的 logout()/reportSessionLost() 里完成（网络线程独占）。
    auto teardownSession = [this]() {
        m_grab->stopGrab();
        m_orderFlow->stopTicketFlows();
    };
    connect(m_login, &ILoginService::loginStateLost, this, teardownSession);
    connect(m_login, &ILoginService::logoutSucceeded, this, teardownSession);
    connect(m_query, &IQueryService::sessionExpired, this, [this]() {
        m_grab->stopGrab();
    });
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
                if (termination.kind == core::orderflow::FlowKind::Order) {
                    m_grab->stopGrab();
                    return;
                }
                // 候补失败：只有「只候补不购票」模式下才停抓票。
                // 两种模式并存时候补失败后订单流程还要继续，界面只关候补视图。
                if (m_config->candidateSetting.onlyCandidate) {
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
                if (onlyCandidate) {
                    m_grab->stopGrab();
                    if (succeeded && m_config->generalSetting.playMusic) {
                        m_music->playMusic();
                    }
                }
            });
    // net 只给出票事实；文案、HTML 与渠道由 app 层的通知服务决定。
    connect(m_orderFlow, &IOrderFlowService::ticketedNoticeReady,
            m_notifications, &NotificationService::sendTicketedNotification, Qt::QueuedConnection);
}

} // namespace app
