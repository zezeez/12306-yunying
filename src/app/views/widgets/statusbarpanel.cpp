#include "app/views/widgets/statusbarpanel.h"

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
    m_loginButton = new QPushButton(tr("登录"));
    m_loginButton->setObjectName(QStringLiteral("secondaryButton"));
    m_loginButton->setMinimumHeight(26);
    m_loginButton->setAccessibleName(tr("登录或注销 12306 账号"));
    connect(m_loginButton, &QPushButton::clicked, this, [this]() {
        if (m_loggedIn) {
            emit logoutRequested();
        } else {
            emit loginRequested();
        }
    });

    m_stateLabel = new QLabel(tr("空闲"));
    m_stateLabel->setObjectName(QStringLiteral("flowState"));
    m_bar->addPermanentWidget(m_stateLabel);

    m_progress = new QProgressBar;
    m_progress->setMaximumSize(120, 20);
    m_progress->setTextVisible(true);
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    // 空闲时不占位：只在抢票/提交时出现。
    m_progress->hide();
    m_bar->addPermanentWidget(m_progress);

    m_qualityLabel = new QLabel;
    // 未测速前不给出"非常好"的判断：中性图标 + 明确说明，避免误导。
    m_qualityLabel->setPixmap(QPixmap(_(":/icon/images/good.png")));
    m_bar->addPermanentWidget(m_qualityLabel);

    m_qualityDescLabel = new QLabel;
    m_qualityDescLabel->setText(_("未测速"));
    m_bar->addPermanentWidget(m_qualityDescLabel);
}

void StatusBarPanel::setLoginState(bool isLogin)
{
    m_loggedIn = isLogin;
    // 文案保持“动作 + 对象”，用户一眼知道点下去会发生什么。
    m_loginButton->setText(isLogin ? _("注销") : _("登录"));
    m_loginButton->setToolTip(isLogin ? _("注销当前账号") : _("登录 12306 账号"));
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
        // "差"不能继续用绿色 good 图标，否则文案与颜色自相矛盾。
        icon = _(":/icon/images/bad.png");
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

void StatusBarPanel::setFlowState(const QString &state)
{
    m_stateLabel->setText(state);
}

void StatusBarPanel::setProgressVisible(bool visible)
{
    m_progress->setVisible(visible);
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
