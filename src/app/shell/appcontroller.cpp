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
                             NotificationService *notifications, ConfigData *config,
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
    // 所有动作都是幂等入口：排队期间用户手动切换也不会被反向翻转。
    connect(m_login, &ILoginService::loginStateLost, this, [this]() {
        m_grab->stopGrab();
    });
    connect(m_query, &IQueryService::sessionExpired, this, [this]() {
        m_grab->stopGrab();
    });
    connect(m_orderFlow, &IOrderFlowService::orderFailed, this, [this](const QString &) {
        m_grab->stopGrab();
    });
    connect(m_orderFlow, &IOrderFlowService::orderSucceeded, this, [this](const QString &) {
        m_grab->stopGrab();
        if (m_config->generalSetting.playMusic) {
            m_music->playMusic();
        }
    });
    connect(m_orderFlow, &IOrderFlowService::candidateFinished, this,
            [this](bool succeeded, const QString &, bool onlyCandidate) {
                if (onlyCandidate) {
                    m_grab->stopGrab();
                    if (succeeded && m_config->generalSetting.playMusic) {
                        m_music->playMusic();
                    }
                } else {
                    emit closeCandidateViewRequested();
                }
            });
    connect(m_orderFlow, &IOrderFlowService::mailReady,
            m_notifications, &NotificationService::sendMail, Qt::QueuedConnection);
    connect(m_orderFlow, &IOrderFlowService::wxNotifyReady,
            m_notifications, &NotificationService::sendWxNotify, Qt::QueuedConnection);
}

} // namespace app
