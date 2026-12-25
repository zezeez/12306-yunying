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
    connect(m_login, &ILoginService::loginConfProbed,
            this, &SessionFlow::onLoginConfProbed, Qt::QueuedConnection);
    connect(m_login, &ILoginService::loginProbeFailed,
            this, &SessionFlow::onLoginProbeFailed, Qt::QueuedConnection);
    connect(m_login, &ILoginService::loginStateLost,
            this, &SessionFlow::onLoginExpired, Qt::QueuedConnection);
    connect(m_login, &ILoginService::logoutSucceeded,
            this, &SessionFlow::onLogoutSucceeded, Qt::QueuedConnection);
    // 以前还有一条 mainWindowShowRequested：它和 loginSucceeded 说的是同一件事
    // （登录成功），只是本地登录那条路只发了它。现在合成一个事实出口。
}

void SessionFlow::setGrabActiveChecker(std::function<bool()> checker)
{
    m_grabActive = std::move(checker);
}

void SessionFlow::setUp()
{
    emit loginPageSetUpRequested();
    // 弹窗时机交给 getLoginConf 的回包：未登录才弹（onLoginConfProbed），
    // 已登录不动，登录成功的 loginSucceeded → showMainWindow() 会保持隐藏。
    // 探测未登录是稳定状态（bb7faf2 后不再发 loginStateLost），弹窗不能依赖
    // loginStateLost——那个信号只保留给保活/下单的真实失效。
}

void SessionFlow::onLoginConfProbed(bool isLogin)
{
    if (!isLogin) {
        showLogin();
    }
}

void SessionFlow::onLoginProbeFailed(const core::FeedbackMessage &message)
{
    // F29：不把"探测失败"伪装成"未登录"；提示保留失败原因，界面仍给出
    // 登录入口作为恢复手段，避免启动时卡在没有控件的等待态。
    emit statusMessage(message.text);
    showLogin();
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
            tr("确认注销吗？"),
            _("当前正处于抢票模式，注销将停止抢票并取消候补排队！"),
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
