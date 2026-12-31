#ifndef APP_UI_APPCONTROLLER_H
#define APP_UI_APPCONTROLLER_H

#include <QObject>

#include "core/protocol/feedback.h"
#include "core/notify/ticketed_notice.h"

class ConfigData;
class ILoginService;
class IOrderFlowService;
class IQueryService;
class IPassengerService;
class ISupportService;

namespace net {
class NetworkExecutor;
}

namespace app {

class GrabController;
class MusicController;
class NotificationService;

// 把网络层的“事实”翻译成界面层的“幂等动作”。
//
// net 只声明订单成功/失败、登录失效、候补结束等事实；停抓票、放音乐、关候补
// 视图这些动作在这里决定，且只调用控制器的幂等入口，不携带跨线程 toggle 语义。
class AppController : public QObject
{
    Q_OBJECT
public:
    // executor：必须注入网络线程调度器。注销/登录失效时 stopTicketFlows() 属于
    // 网络域入口，禁止在 GUI 线程直调（debug 断言中止、release 静默丢弃），
    // 必须经 executor->post() 投递到网络线程（R2-P0-01）。
    explicit AppController(ILoginService *login, IQueryService *query,
                           IPassengerService *passenger,
                           IOrderFlowService *orderFlow, ISupportService *support,
                           GrabController *grab, MusicController *music,
                           NotificationService *notifications, const ConfigData *config,
                           net::NetworkExecutor *executor, QObject *parent = nullptr);

    // 本次抓票会话里候补是否已经兑现。成功后供查询组装处关闭 wantCandidate，
    // 避免后续查询结果再次进入候补分析、重复下候补单。新一轮抓票开始时复位。
    bool candidateSucceeded() const { return m_candidateSucceeded; }

signals:
    // N33：失败终态的用户可见原因。category 决定严重程度，detail 是 net 层
    // 给出的不含敏感信息的短说明；由 MainWindow 统一落到 toast/日志/状态栏。
    void flowFailed(const core::FeedbackMessage &feedback);
    // 出票/候补成功事实：主窗口据此显示常驻成功横幅（通知服务仍独立发通知）。
    void ticketedReady(const core::notify::TicketedNotice &notice);
    // H6：只候补模式已有待支付候补单，主窗口据此显示常驻横幅与「去支付」。
    void pendingCandidateOrderExists();
    // M7：车次被自动冻结，主窗口给出合并提示与「查看/解冻」入口。
    void frozenTrainNotice(const QString &trainLabel, int seconds);
    // 选座/选铺被截断或忽略的可见提示（Info 级，不停止抢票）。
    void userNotice(const core::FeedbackMessage &feedback);

private:
    ILoginService *m_login = nullptr;
    IQueryService *m_query = nullptr;
    IPassengerService *m_passenger = nullptr;
    IOrderFlowService *m_orderFlow = nullptr;
    ISupportService *m_support = nullptr;
    GrabController *m_grab = nullptr;
    MusicController *m_music = nullptr;
    NotificationService *m_notifications = nullptr;
    const ConfigData *m_config = nullptr;
    net::NetworkExecutor *m_executor = nullptr;
    // 运行时候补成功标志：不受持久化配置影响，只表示"本次会话已拿到候补票"。
    bool m_candidateSucceeded = false;
};

} // namespace app

#endif // APP_UI_APPCONTROLLER_H
