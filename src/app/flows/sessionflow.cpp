#include "app/flows/sessionflow.h"

#include "core/domain/literals.h"
#include "net/contracts/iloginservice.h"
#include "net/transport/networkexecutor.h"

#include <QPointer>

namespace app {

SessionFlow::SessionFlow(net::NetworkExecutor *executor, ILoginService *login, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_login(login)
{
    connect(m_login, &ILoginService::loginSucceeded,
            this, &SessionFlow::onLoginSucceeded, Qt::QueuedConnection);
    connect(m_login, &ILoginService::loginStateLost,
            this, &SessionFlow::onLoginExpired, Qt::QueuedConnection);
    connect(m_login, &ILoginService::logoutSucceeded,
            this, &SessionFlow::onLogoutSucceeded, Qt::QueuedConnection);
    connect(m_login, &ILoginService::mainWindowShowRequested,
            this, &SessionFlow::showMainWindow, Qt::QueuedConnection);
}

void SessionFlow::setGrabActiveChecker(std::function<bool()> checker)
{
    m_grabActive = std::move(checker);
}

void SessionFlow::setUp()
{
    emit loginPageSetUpRequested();
}

void SessionFlow::onLoginSucceeded()
{
    emit statusMessage(QStringLiteral("当前状态：已登陆"));
    showMainWindow();
    emit loginStateChanged(true);
}

void SessionFlow::onLoginExpired()
{
    emit statusMessage(QStringLiteral("当前状态：未登陆"));
    showLogin();
    emit loginStateChanged(false);
}

void SessionFlow::showLogin()
{
    emit loginPageVisibilityRequested(true);
}

void SessionFlow::showMainWindow()
{
    emit loginPageVisibilityRequested(false);
}

void SessionFlow::logout()
{
    if (m_grabActive && m_grabActive()) {
        QPointer<SessionFlow> guard(this);
        emit confirmationRequested(
            tr("确认注销吗？"), _("当前正处于抢票模式，注销后将无法抢票！"),
            FlowPromptStyle::Warning,
            [guard](bool yes) {
                if (yes && guard) {
                    guard->m_executor->post([login = guard->m_login]() { login->logout(); });
                }
            });
        return;
    }
    m_executor->post([login = m_login]() { login->logout(); });
}

void SessionFlow::onLogoutSucceeded()
{
    showLogin();
    emit loginStateChanged(false);
}

} // namespace app
