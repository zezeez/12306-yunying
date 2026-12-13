#ifndef APP_UI_APPCONTROLLER_H
#define APP_UI_APPCONTROLLER_H

#include <QObject>

class ConfigData;
class ILoginService;
class IOrderFlowService;
class IQueryService;
class ISupportService;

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
    explicit AppController(ILoginService *login, IQueryService *query,
                           IOrderFlowService *orderFlow, ISupportService *support,
                           GrabController *grab, MusicController *music,
                           NotificationService *notifications, const ConfigData *config,
                           QObject *parent = nullptr);

    // 本次抓票会话里候补是否已经兑现。成功后供查询组装处关闭 wantCandidate，
    // 避免后续查询结果再次进入候补分析、重复下候补单。新一轮抓票开始时复位。
    bool candidateSucceeded() const { return m_candidateSucceeded; }

signals:
    // 设置页订阅：退出候补模式只是界面状态复位，不再由网络线程直接改勾选框。
    void closeCandidateViewRequested();

private:
    ILoginService *m_login = nullptr;
    IQueryService *m_query = nullptr;
    IOrderFlowService *m_orderFlow = nullptr;
    ISupportService *m_support = nullptr;
    GrabController *m_grab = nullptr;
    MusicController *m_music = nullptr;
    NotificationService *m_notifications = nullptr;
    const ConfigData *m_config = nullptr;
    // 运行时候补成功标志：不受持久化配置影响，只表示"本次会话已拿到候补票"。
    bool m_candidateSucceeded = false;
};

} // namespace app

#endif // APP_UI_APPCONTROLLER_H
