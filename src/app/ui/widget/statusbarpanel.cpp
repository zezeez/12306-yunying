#include "app/ui/widget/statusbarpanel.h"

#include <QLabel>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>

#include "core/domain/literals.h"

StatusBarPanel::StatusBarPanel(QStatusBar *bar, QObject *parent)
    : QObject(parent)
    , m_bar(bar)
{
    m_loginButton = new QPushButton(tr("点我登陆"));
    connect(m_loginButton, &QPushButton::pressed, this, [this]() {
        if (m_loggedIn) {
            emit logoutRequested();
        } else {
            emit loginRequested();
        }
    });

#ifdef HAS_CDN
    m_cdnLabel = new QLabel;
    m_cdnLabel->setText(_("CDN: 0 "));
    m_bar->addPermanentWidget(m_cdnLabel);
#endif

    m_progress = new QProgressBar;
    m_progress->setMaximumSize(100, 20);
    m_bar->addPermanentWidget(m_progress);

    m_qualityLabel = new QLabel;
    m_qualityLabel->setPixmap(QPixmap(_(":/icon/images/perfect.png")));
    m_bar->addPermanentWidget(m_qualityLabel);

    m_qualityDescLabel = new QLabel;
    m_qualityDescLabel->setText(_("非常好"));
    m_bar->addPermanentWidget(m_qualityDescLabel);
}

void StatusBarPanel::setLoginState(bool isLogin)
{
    m_loggedIn = isLogin;
    m_loginButton->setText(isLogin ? _("点我注销") : _("点我登陆"));
}

void StatusBarPanel::setCdnCount(int num)
{
    if (m_cdnLabel) {
        m_cdnLabel->setText(_("CDN: %1 ").arg(num));
    }
}

void StatusBarPanel::setNetQuality(int ms)
{
    // 资源里只有 perfect/good/bad 三张图，500-1000ms 档沿用 good 图但文案标为“差”。
    int status = 0;
    QString icon;
    QString desc;

    if (ms == -1) {
        status = 4;
        icon = _(":/icon/images/bad.png");
        desc = tr("中断");
    } else if (ms < 100) {
        status = 0;
        icon = _(":/icon/images/perfect.png");
        desc = _("%1ms 非常好").arg(ms);
    } else if (ms < 500) {
        status = 1;
        icon = _(":/icon/images/good.png");
        desc = _("%1ms 良好").arg(ms);
    } else if (ms < 1000) {
        status = 2;
        icon = _(":/icon/images/good.png");
        desc = _("%1ms 差").arg(ms);
    } else {
        status = 3;
        icon = _(":/icon/images/bad.png");
        desc = _("%1ms 非常差").arg(ms);
    }

    m_qualityDescLabel->setText(desc);
    if (status != m_lastQuality) {
        m_lastQuality = status;
        m_qualityLabel->setPixmap(QPixmap(icon));
    }
}

void StatusBarPanel::showMessage(const QString &message)
{
    m_bar->showMessage(message);
}

void StatusBarPanel::setProgressMaximum(int maximum)
{
    m_progress->setRange(0, maximum);
}

void StatusBarPanel::resetProgress()
{
    m_progress->reset();
}

void StatusBarPanel::advanceProgress(int increment)
{
    m_progress->setValue(m_progress->value() + increment);
}
