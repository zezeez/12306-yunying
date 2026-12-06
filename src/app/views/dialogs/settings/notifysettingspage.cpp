#include "app/views/dialogs/settings/notifysettingspage.h"
#include "core/config/config_store.h"
#include "core/config/configdata.h"
#include "core/config/config_keys.h"
#include "core/domain/literals.h"
#include <QCheckBox>
#include <QLabel>
#include <QHBoxLayout>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>
#include <QButtonGroup>
#include <QLineEdit>
#include <QComboBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include "core/domain/email_address.h"
#include "app/services/notificationservice.h"
#include <QGroupBox>


namespace app {

NotifySettingsPage::NotifySettingsPage(core::ConfigStore &settings, ConfigData *config,
                                        app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void NotifySettingsPage::build(QTabWidget *tab)
{
    core::ConfigStore &setting = m_settings;
    QStringList domailName = {
        _("@163.com"),
        _("@126.com"),
        _("@qq.com"),
        _("@outlook.com"),
        _("@sina.com"),
        _("@gmail.com"),
        _("@yahoo.com"),
        _("@139.com"),
        _("@189.cn"),
        _("@wo.cn"),
        _("@88.com")
    };
    QCheckBox *notifyEmailCB = new QCheckBox(tr("启用邮件通知"));
    connect(notifyEmailCB, &QCheckBox::toggled, this, [=] (bool checked) {
        core::ConfigStore &setting = m_settings;
        setting.setValue(core::kEmailNotifyEmailNotifyEn, checked);
    });
    bool checked = setting.value(core::kEmailNotifyEmailNotifyEn, false).value<bool>();
    notifyEmailCB->setChecked(checked);
    QVBoxLayout *vlayout = new QVBoxLayout;
    QRadioButton *easyRb = new QRadioButton(tr("简易"));
    QRadioButton *advanceRb = new QRadioButton(tr("高级"));
    QButtonGroup *bg = new QButtonGroup;
    bg->addButton(easyRb);
    bg->addButton(advanceRb);
    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->addWidget(easyRb);
    hlayout->addWidget(advanceRb);
    hlayout->addStretch();
    vlayout->addWidget(notifyEmailCB);
    vlayout->addLayout(hlayout);
    hlayout = new QHBoxLayout;
    QLineEdit *senderLe = new QLineEdit;
    QLineEdit *authCodeLe = new QLineEdit;
    QCheckBox *keepAuthCodeCB = new QCheckBox(tr("记住授权码"));
    QLineEdit *recevierLe = new QLineEdit;
    QLineEdit *domainLe = new QLineEdit;
    recevierLe->setPlaceholderText(tr("需要@xxx后缀，多个收件人以，分隔"));
    recevierLe->setToolTip(_("收件人可以填发件人自己"));
    QComboBox *domainCB = new QComboBox;
    domainCB->addItems(domailName);
    // 发件人地址只保留一种规范表示：完整地址 local@domain（见 core/domain/email_address.h）。
    // 简易模式下输入框显示本地部分、域名由下拉框提供，编辑后再拼回完整地址；高级模式
    // 下输入框直接是完整地址。两条路径写进 ConfigData 与 QSettings 的都是同一个完整
    // 地址，避免"内存一个值、磁盘另一个值"互相覆盖（旧实现在简易模式下把 foo@163.com
    // 写进内存、把 foo 写进磁盘，setValue 触发重载后内存又被改回 foo，sendMail() 于是
    // 拿 foo 当发件人；若上次是下拉框写的，重启后还会拼成 foo@163.com@163.com）。
    const QStringList emailServer = {
        _("smtp.163.com"),
        _("smtp.126.com"),
        _("smtp.qq.com"),
        _("smtp.outlook.com"),
        _("smtp.sina.com"),
        _("smtp.gmail.com"),
        _("smtp.mail.yahoo.com"),
        _("smtp.139.com"),
        _("smtp.189.cn"),
        _("smtp.wo.cn"),
        _("smtp.88.com")
    };
    auto storeSender = [this] (const QString &full) {
        core::ConfigStore &setting = m_settings;
        setting.setValue(core::kEmailNotifySenderMailDdress, full);
    };
    auto smtpServerForDomain = [domailName, emailServer] (const QString &domain) {
        const int index = static_cast<int>(domailName.indexOf(domain));
        if (index >= 0 && index < emailServer.size()) {
            return emailServer[index];
        }
        if (domain == _("@yahoo.com")) {
            return _("smtp.mail.yahoo.com");
        }
        QString suffix = domain;
        if (suffix.startsWith(QLatin1Char('@'))) {
            suffix = suffix.mid(1);
        }
        return suffix.isEmpty() ? QString() : _("smtp.") + suffix;
    };
    connect(domainCB, &QComboBox::currentTextChanged, this, [=] (const QString &text) {
        ConfigData *configData = m_config;
        if (configData->notifySetting.emailNotify.advanceMode) {
            return;     // 高级模式的域名填在输入框里，下拉框不参与
        }
        const core::EmailAddressParts parts = core::splitEmailAddress(
            configData->notifySetting.emailNotify.senderEmailAddress);
        if (!parts.local.isEmpty()) {
            storeSender(core::composeEmailAddress(parts.local, text));
        }
        const QString server = smtpServerForDomain(text);
        if (!server.isEmpty()) {
            core::ConfigStore &setting = m_settings;
            setting.setValue(core::kEmailNotifyEmailServer, server);
            domainLe->setText(server);
        }
    });
    connect(senderLe, &QLineEdit::textChanged, this, [=] (const QString &text) {
        ConfigData *configData = m_config;
        const QString trimmed = text.trimmed();
        const bool easy = !configData->notifySetting.emailNotify.advanceMode;
        const core::EmailAddressParts parts = core::splitEmailAddress(trimmed);
        // 简易模式下即使把完整地址粘进来，也先拆出本地部分再拼，避免出现 a@b.com@b.com。
        const QString full = easy
            ? core::composeEmailAddress(parts.local, domainCB->currentText())
            : core::normalizeEmailAddress(trimmed);
        storeSender(full);
        if (easy && text != parts.local) {
            const QSignalBlocker blocker(senderLe);
            senderLe->setText(parts.local);
        }
        if (easy) {
            const QString server = smtpServerForDomain(domainCB->currentText());
            if (!server.isEmpty()) {
                core::ConfigStore &setting = m_settings;
                setting.setValue(core::kEmailNotifyEmailServer, server);
                domainLe->setText(server);
            }
        }
    });
    connect(authCodeLe, &QLineEdit::textChanged, this,
            [this](const QString& text)
            {
                ConfigData* configData = m_config;
                if (configData->notifySetting.emailNotify.keepAuthCode && !text.isEmpty())
                {
                    core::ConfigStore& setting = m_settings;
                    // 加密在持久化层完成，模型里始终是明文。
                    setting.setValue(core::kEmailNotifyAuthCode, text.trimmed());
                }
                else if (!configData->notifySetting.emailNotify.keepAuthCode)
                {
                    // 取消"记住授权码"时立刻删掉已落盘的密文（旧实现只改布尔值）。
                    core::ConfigStore& setting = m_settings;
                    setting.remove(core::kEmailNotifyAuthCode);
                }
            });
    // 模型里的授权码已经是明文（解密在 ConfigData::loadFromStore() 里做），
    // 这里直接读模型，不要再 unprotect 一次。
    const QString authCode = m_config->notifySetting.emailNotify.authCode;
    if (!authCode.isEmpty()) {
        authCodeLe->setText(authCode);
    }
    QString text;
    authCodeLe->setPlaceholderText(_("授权码"));
    authCodeLe->setEchoMode(QLineEdit::Password);
    connect(recevierLe, &QLineEdit::textChanged, this,
            [this](const QString& text)
            {
                // 收件人在 schema 里是 StringList，写进去的必须是列表；同时丢掉空项，
                // 免得用户多打一个逗号就出现一个空收件人。
                QStringList receivers;
                const QStringList address = text.split(QLatin1Char(','));
                for (const QString& addr : address)
                {
                    const QString trimmed = addr.trimmed();
                    if (!trimmed.isEmpty())
                    {
                        receivers.append(trimmed);
                    }
                }
                core::ConfigStore& setting = m_settings;
                setting.setValue(core::kEmailNotifyReceiverMailAddress, receivers);
            });
    // 从已经装载好的模型取（而不是再从 store 读一次原始类型），编辑框里显示
    // 逗号分隔的字符串。
    recevierLe->setText(
        m_config->notifySetting.emailNotify.receiverEmailAddress.join(QLatin1Char(',')));

    QLabel *label = new QLabel(tr("发件人"));
    hlayout->addWidget(label);
    hlayout->addWidget(senderLe);
    hlayout->addWidget(domainCB);
    vlayout->addLayout(hlayout);
    label = new QLabel(tr("授权码"));
    hlayout = new QHBoxLayout;
    hlayout->addWidget(label);
    hlayout->addWidget(authCodeLe);
    vlayout->addLayout(hlayout);
    hlayout = new QHBoxLayout;
    label = new QLabel(tr("收件人"));
    hlayout->addWidget(label);
    hlayout->addWidget(recevierLe);
    vlayout->addLayout(hlayout);

    emailTestMsgLa = new QLabel;
    emailTestMsgLa->setStyleSheet(_("color: red"));
    vlayout->addWidget(emailTestMsgLa);

    connect(domainLe, &QLineEdit::textChanged, this,
            [this](const QString& text)
            {
                core::ConfigStore& setting = m_settings;
                setting.setValue(core::kEmailNotifyEmailServer, text);
            });
    text = setting.value(core::kEmailNotifyEmailServer,
                         QString()).value<QString>();
    domainLe->setText(text);
    QLabel *smtpDomailLa = new QLabel(tr("smtp域名"));

    hlayout = new QHBoxLayout;
    hlayout->addWidget(smtpDomailLa);
    hlayout->addWidget(domainLe);
    vlayout->addLayout(hlayout);
    QLabel *smtpPortLa = new QLabel(tr("smtp端口"));
    hlayout = new QHBoxLayout;
    hlayout->addWidget(smtpPortLa);
    QCheckBox *useSsl = new QCheckBox(tr("ssl加密发送"));
    QSpinBox *portSb = new QSpinBox;
    connect(portSb, &QSpinBox::valueChanged, this, [this] (int value) {
        core::ConfigStore &setting = m_settings;
        setting.setValue(core::kEmailNotifyEmailPort, value);
    });
    int value = setting.value(core::kEmailNotifyEmailPort,
                         465).value<int>();
    portSb->setMinimum(1);
    portSb->setMaximum(65535);
    portSb->setValue(value);
    portSb->setMinimumWidth(60);
    portSb->setAlignment(Qt::AlignRight);
    hlayout->addWidget(portSb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    smtpDomailLa->hide();
    domainLe->hide();
    smtpPortLa->hide();
    portSb->hide();
    connect(advanceRb, &QPushButton::toggled, this, [=] (bool checked) {
        if (checked) {
            domainCB->hide();
            smtpDomailLa->show();
            domainLe->show();
            smtpPortLa->show();
            portSb->show();
            senderLe->setPlaceholderText(tr("需要@xxx后缀"));
        } else {
            domainCB->show();
            smtpDomailLa->hide();
            domainLe->hide();
            smtpPortLa->hide();
            portSb->hide();
            senderLe->setPlaceholderText(tr("不需要@xxx后缀"));
            portSb->setValue(useSsl->isChecked() ? 465 : 25);
        }
        core::ConfigStore &setting = m_settings;
        setting.setValue(core::kEmailNotifyAdvanceMode, checked);
        ConfigData *configData = m_config;
        // 切换模式后输入框语义变了（简易模式=本地部分，高级模式=完整地址），同步一次
        // 显示；ConfigData 里始终是完整地址，这里只是换一种展示方式。
        const core::EmailAddressParts parts = core::splitEmailAddress(
            configData->notifySetting.emailNotify.senderEmailAddress);
        if (!checked) {
            const int domainIndex = static_cast<int>(domailName.indexOf(parts.domain));
            if (domainIndex >= 0) {
                const QSignalBlocker domainBlocker(domainCB);
                domainCB->setCurrentIndex(domainIndex);
            }
        }
        {
            const QSignalBlocker senderBlocker(senderLe);
            senderLe->setText(checked ? core::composeEmailAddress(parts.local, parts.domain)
                                      : parts.local);
        }
    });
    checked = setting.value(core::kEmailNotifyAdvanceMode,
                               false).value<bool>();
    advanceRb->setChecked(checked);
    easyRb->setChecked(!checked);
    senderLe->setPlaceholderText(checked ? tr("需要@xxx后缀") : tr("不需要@xxx后缀"));

    connect(useSsl, &QCheckBox::toggled, this, [this, advanceRb] (bool checked) {
        core::ConfigStore &setting = m_settings;
        setting.setValue(core::kEmailNotifyEmailEnableSsl, checked);
        if (!advanceRb->isChecked()) {
            // 简易模式下端口由 SSL 决定，同样走单一写入入口，避免只改内存。
            setting.setValue(core::kEmailNotifyEmailPort, checked ? 465 : 25);
        }
    });
    checked = setting.value(core::kEmailNotifyEmailEnableSsl,
                            true).value<bool>();
    useSsl->setChecked(checked);
    vlayout->addWidget(useSsl);
    connect(keepAuthCodeCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigStore &setting = m_settings;
        setting.setValue(core::kEmailNotifyKeepAuthCode, checked);
        if (!checked) {
            setting.remove(core::kEmailNotifyAuthCode);
        }
    });
    checked = setting.value(core::kEmailNotifyKeepAuthCode,
                            true).value<bool>();
    keepAuthCodeCB->setChecked(checked);
    vlayout->addWidget(keepAuthCodeCB);

    text = setting.value(core::kEmailNotifySenderMailDdress,
                                 QString()).value<QString>();
    {
        // 载入时把历史值归一化成完整地址：老版本的简易模式可能只存了本地部分，
        // 那样 sendMail() 会拿 foo 当发件人、被 SMTP 拒绝。归一化后立刻写回。
        const bool easy = !advanceRb->isChecked();
        const core::EmailAddressParts parts = core::splitEmailAddress(text);
        if (parts.hasDomain()) {
            const int domainIndex = static_cast<int>(domailName.indexOf(parts.domain));
            if (domainIndex >= 0) {
                const QSignalBlocker domainBlocker(domainCB);
                domainCB->setCurrentIndex(domainIndex);
            }
        }
        QString domain = parts.domain;
        if (domain.isEmpty() && easy) {
            domain = domainCB->currentText();
        }
        const QString full = core::composeEmailAddress(parts.local, domain);
        {
            const QSignalBlocker senderBlocker(senderLe);
            senderLe->setText(easy ? parts.local : full);
        }
        if (!full.isEmpty() && full != text.trimmed()) {
            storeSender(full);
        }
        if (easy && m_config->notifySetting.emailNotify.emailServer.isEmpty()) {
            const QString server = smtpServerForDomain(domain);
            if (!server.isEmpty()) {
                core::ConfigStore &serverSetting = m_settings;
                serverSetting.setValue(core::kEmailNotifyEmailServer, server);
                domainLe->setText(server);
            }
        }
    }
    QHBoxLayout *hlayout1 = new QHBoxLayout;
    QPushButton *testMail = new QPushButton(tr("测试发送"));
    connect(testMail, &QPushButton::clicked, this, &NotifySettingsPage::sendTestMail);
    testMail->setToolTip(tr("您稍后将收到主题为'云映状态通知'的邮件"));
    hlayout1->addStretch();
    hlayout1->addWidget(testMail);
    hlayout1->addStretch();
    vlayout->addLayout(hlayout1);
    vlayout->addStretch();
    hlayout = new QHBoxLayout;
    hlayout->addLayout(vlayout);
    hlayout->addStretch();

    QWidget *widget = new QWidget;
    widget->setLayout(hlayout);
    tab->addTab(widget, tr("邮件通知"));
}

void NotifySettingsPage::sendTestMail()
{
    // 投递交给通知服务，本页只负责触发。
    if (m_notifications != nullptr) {
        m_notifications->sendTestMail();
    }
}

void NotifySettingsPage::wireServiceEvents()
{
    // 邮件投递回执由服务发出，这里只把它显示到状态标签上。
    if (m_notifications == nullptr || emailTestMsgLa == nullptr) {
        return;
    }
    connect(m_notifications, &app::NotificationService::mailStatus,
            emailTestMsgLa, &QLabel::setText, Qt::QueuedConnection);
}

} // namespace app
