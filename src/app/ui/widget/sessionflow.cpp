#include "app/ui/widget/sessionflow.h"

#include "app/ui/dialog/logindialog.h"
#include "core/domain/literals.h"
#include "net/iloginservice.h"
#include "net/nethelper.h"
#include "net/netevents.h"

#include <QMessageBox>

namespace app {

SessionFlow::SessionFlow(NetHelper *net, ConfigData *config, QWidget *dialogParent, QObject *parent)
    : QObject(parent), m_net(net), m_dialogParent(dialogParent)
{
    m_dialog = new LoginDialog(net, config, dialogParent);
    m_dialog->wireNetEvents();

    connect(net->login(), &ILoginService::loginSucceeded,
            this, &SessionFlow::onLoginSucceeded, Qt::QueuedConnection);
    connect(net->events(), &NetEvents::loginExpired,
            this, &SessionFlow::onLoginExpired, Qt::QueuedConnection);
    connect(net->login(), &ILoginService::logoutSucceeded,
            this, &SessionFlow::onLogoutSucceeded, Qt::QueuedConnection);
    connect(net->login(), &ILoginService::mainWindowShowRequested,
            this, &SessionFlow::showMainWindow, Qt::QueuedConnection);
}

void SessionFlow::setGrabActiveChecker(std::function<bool()> checker)
{
    m_grabActive = std::move(checker);
}

LoginDialog *SessionFlow::dialog() const
{
    return m_dialog;
}

void SessionFlow::setUp()
{
    m_dialog->setUp();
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
    m_dialog->reset();
    m_dialog->show();
}

void SessionFlow::showMainWindow()
{
    m_dialog->hide();
}

void SessionFlow::logout()
{
    if (m_grabActive && m_grabActive()) {
        const QMessageBox::StandardButton clicked = QMessageBox::warning(
            m_dialogParent, tr("确认注销吗？"),
            _("当前正处于抢票模式，注销后将无法抢票！"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (clicked == QMessageBox::No) {
            return;
        }
    }
    NetHelper *net = m_net;
    net->post([net]() { net->login()->logout(); });
}

void SessionFlow::onLogoutSucceeded()
{
    showLogin();
    emit loginStateChanged(false);
}

} // namespace app
