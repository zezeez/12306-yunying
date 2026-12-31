#include "app/views/dialogs/settings/notifysettingspage.h"
#include "core/config/config_service.h"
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
#include <QTimer>
#include <QRegularExpression>
#include <QStyle>
#include "core/domain/email_address.h"
#include "app/services/notificationservice.h"
#include <QFormLayout>
#include <QGroupBox>

namespace {

// M26：通知状态标签按动态属性 state（error/success/pending）着色，并同步刷新 QSS。
void setNotifyStatus(QLabel *label, const QString &text, const char *state)
{
    if (label == nullptr) {
        return;
    }
    label->setProperty("state", state);
    label->setText(text);
    label->style()->unpolish(label);
    label->style()->polish(label);
}

bool parseReceiversInput(const QString &text, QStringList &receivers, QString &invalid)
{
    static const QRegularExpression sep(QStringLiteral("[,，;；\\s]+"));
    const QStringList tokens = text.split(sep, Qt::SkipEmptyParts);
    receivers.clear();
    invalid.clear();
    for (const QString &addr : tokens) {
        const QString trimmed = addr.trimmed();
        const int at = trimmed.indexOf(QLatin1Char('@'));
        if (at <= 0 || at == trimmed.size() - 1
            || trimmed.indexOf(QLatin1Char('@'), at + 1) >= 0
            || trimmed.contains(QLatin1Char(' '))) {
            if (invalid.isEmpty()) {
                invalid = trimmed;
            }
            continue;
        }
        receivers.append(trimmed);
    }
    return invalid.isEmpty() && !receivers.isEmpty();
}

} // namespace
namespace app {

NotifySettingsPage::NotifySettingsPage(core::ConfigService &settings, const ConfigData *config,
                                        app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void NotifySettingsPage::build(QTabWidget *tab)
{
    core::ConfigService &setting = m_settings;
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
    m_enableCb = notifyEmailCB;
    connect(notifyEmailCB, &QCheckBox::toggled, this, [=] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kEmailNotifyEmailNotifyEn, checked);
    });
    bool checked = setting.value(core::kEmailNotifyEmailNotifyEn, false).value<bool>();
    notifyEmailCB->setChecked(checked);
    QVBoxLayout *vlayout = new QVBoxLayout;
    QRadioButton *easyRb = new QRadioButton(tr("简易"));
    QRadioButton *advanceRb = new QRadioButton(tr("高级"));
    QButtonGroup *bg = new QButtonGroup(this);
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
    m_senderLe = senderLe;
    QLineEdit *authCodeLe = new QLineEdit;
    m_authCodeLe = authCodeLe;
    // I86：与微信 SendKey 页对称，授权码可切换显示/隐藏。
    QPushButton *authCodeToggle = new QPushButton(tr("显示"));
    authCodeToggle->setObjectName(QStringLiteral("linkButton"));
    authCodeToggle->setCheckable(true);
    authCodeToggle->setToolTip(tr("显示或隐藏授权码"));
    authCodeToggle->setAccessibleName(tr("显示或隐藏授权码"));
    authCodeToggle->setMinimumWidth(44);
    m_authCodeToggle = authCodeToggle;
    connect(authCodeToggle, &QPushButton::toggled, this,
            [authCodeLe, authCodeToggle](bool shown) {
                authCodeLe->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
                authCodeToggle->setText(shown ? tr("隐藏") : tr("显示"));
            });
    QCheckBox *keepAuthCodeCB = new QCheckBox(tr("记住授权码"));
    QLineEdit *recevierLe = new QLineEdit;
    m_receiverLe = recevierLe;
    QLineEdit *domainLe = new QLineEdit;
    m_domainLe = domainLe;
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
    auto storeSender = [this] (const QString &full) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kEmailNotifySenderMailDdress, full);
    };
    // 域名 → SMTP 主机映射已经下沉到 core::smtpServerForDomain（可脱离控件单测），
    // 这里只剩下拉框选项与配置的绑定。
    connect(domainCB, &QComboBox::currentTextChanged, this, [=] (const QString &text) {
        const ConfigData *configData = m_config;
        if (configData->notifySetting.emailNotify.advanceMode) {
            return;     // 高级模式的域名填在输入框里，下拉框不参与
        }
        const core::EmailAddressParts parts = core::splitEmailAddress(
            configData->notifySetting.emailNotify.senderEmailAddress);
        if (!parts.local.isEmpty()) {
            storeSender(core::composeEmailAddress(parts.local, text));
        }
        const QString server = m_settings.smtpServerForDomain(text);
        if (!server.isEmpty()) {
            core::ConfigService &setting = m_settings;
            setting.setValue(core::kEmailNotifyEmailServer, server);
            domainLe->setText(server);
        }
    });
    // #6：逐键写配置会触发 sync；改为编辑结束（失焦/回车）时才持久化一次。
    connect(senderLe, &QLineEdit::editingFinished, this, [=] () {
        const QString text = senderLe->text();
        const ConfigData *configData = m_config;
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
            const QString server = m_settings.smtpServerForDomain(domainCB->currentText());
            if (!server.isEmpty()) {
                core::ConfigService &setting = m_settings;
                setting.setValue(core::kEmailNotifyEmailServer, server);
                domainLe->setText(server);
            }
        }
    });
    // N03：授权码是秘密键。每敲一个字符就 setValue 会在 macOS/Linux 上拉起一次
    // 钥匙串子进程 + 嵌套事件循环（20s 上限），并且 busy 期间的写入会被静默丢弃。
    // 改为编辑结束（失焦/回车）才持久化一次；"记住"关闭或文本为空则真正删除密文。
    connect(authCodeLe, &QLineEdit::editingFinished, this, [this, authCodeLe]() {
        core::ConfigService &setting = m_settings;
        const QString text = authCodeLe->text().trimmed();
        const bool keep = m_config->notifySetting.emailNotify.keepAuthCode;
        if (keep && !text.isEmpty()) {
            // 加密在持久化层完成，模型里始终是明文。
            setting.setValue(core::kEmailNotifyAuthCode, text);
        } else if (!text.isEmpty()) {
            // M26：未勾选“记住授权码”时，测试发送同样要用界面当前输入的授权码。
            // 用 ConfigWriteGuard 只同步内存模型、不写盘，避免 remove() 把内存值也抹掉。
            core::ConfigService::ConfigWriteGuard guard;
            setting.setValue(core::kEmailNotifyAuthCode, text);
        } else {
            // R2-L7：清空授权码与取消"记住授权码"都必须删除已落盘的密文，
            // 避免退出时 saveToStore() 又写回磁盘。
            setting.remove(core::kEmailNotifyAuthCode);
        }
    });
    // 模型里的授权码已经是明文（解密在 ConfigData::loadFromStore() 里做），
    // 这里直接读模型，不要再 unprotect 一次。回填时屏蔽信号，不把存量值当新输入写回。
    const QString authCode = m_config->notifySetting.emailNotify.authCode;
    if (!authCode.isEmpty()) {
        const QSignalBlocker blocker(authCodeLe);
        authCodeLe->setText(authCode);
    }
    QString text;
    authCodeLe->setPlaceholderText(_("授权码"));
    authCodeLe->setEchoMode(QLineEdit::Password);
    // #6：编辑结束才写，避免逐键触发配置写入与 sync。
    // M26：与测试发送共用 validateReceivers()；非法时不覆盖已保存列表并给出可见错误。
    connect(recevierLe, &QLineEdit::editingFinished, this, [this]() {
        validateReceivers(true);
    });
    // L7：普通文本字段去抖即时落盘，与「各页修改即时保存」一致；秘密字段仍只在失焦写。
    m_plainEditTimer = new QTimer(this);
    m_plainEditTimer->setSingleShot(true);
    m_plainEditTimer->setInterval(300);
    connect(m_plainEditTimer, &QTimer::timeout, this, &NotifySettingsPage::commitPlainEdits);
    for (QLineEdit *le : {senderLe, recevierLe, domainLe}) {
        connect(le, &QLineEdit::textChanged, this, [this]() { schedulePlainEditCommit(); });
    }
    // 从已经装载好的模型取（而不是再从 store 读一次原始类型），编辑框里显示
    // 逗号分隔的字符串。
    recevierLe->setText(
        m_config->notifySetting.emailNotify.receiverEmailAddress.join(QLatin1Char(',')));

    // L63：通知页改用 QFormLayout 并右对齐标签，避免简易/高级切换时标签错位。
    QFormLayout *emailForm = new QFormLayout;
    emailForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    emailForm->setHorizontalSpacing(10);
    emailForm->setVerticalSpacing(8);

    QLabel *label = new QLabel(tr("发件人"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    label->setBuddy(senderLe);
    QWidget *senderField = new QWidget;
    QHBoxLayout *senderRow = new QHBoxLayout(senderField);
    senderRow->setContentsMargins(0, 0, 0, 0);
    senderRow->addWidget(senderLe, 1);
    senderRow->addWidget(domainCB, 0);
    emailForm->addRow(label, senderField);

    label = new QLabel(tr("授权码"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    label->setBuddy(authCodeLe);
    // I86：“记住授权码”紧跟授权码字段，不再散落在 SSL 复选框之后。
    QWidget *authField = new QWidget;
    QHBoxLayout *authRow = new QHBoxLayout(authField);
    authRow->setContentsMargins(0, 0, 0, 0);
    authRow->setSpacing(6);
    authRow->addWidget(authCodeLe, 1);
    authRow->addWidget(authCodeToggle);
    authRow->addWidget(keepAuthCodeCB);
    emailForm->addRow(label, authField);

    QLabel *authCodeHint = new QLabel(
        tr("授权码不是邮箱登录密码，请在邮箱设置→POP3/SMTP 中开启并生成"));
    authCodeHint->setObjectName(QStringLiteral("settingsHint"));
    authCodeHint->setWordWrap(true);
    emailForm->addRow(QString(), authCodeHint);

    label = new QLabel(tr("收件人"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    label->setBuddy(recevierLe);
    emailForm->addRow(label, recevierLe);

    emailTestMsgLa = new QLabel;
    emailTestMsgLa->setObjectName(QStringLiteral("notifyTestStatus"));
    emailTestMsgLa->setProperty("state", QStringLiteral("pending"));
    emailTestMsgLa->setWordWrap(true);
    vlayout->addWidget(emailTestMsgLa);

    // #6：编辑结束才写，避免逐键触发配置写入与 sync。
    connect(domainLe, &QLineEdit::editingFinished, this,
            [this, domainLe]()
            {
                core::ConfigService& setting = m_settings;
                setting.setValue(core::kEmailNotifyEmailServer, domainLe->text());
            });
    text = setting.value(core::kEmailNotifyEmailServer,
                         QString()).value<QString>();
    domainLe->setText(text);
    QLabel *smtpDomailLa = new QLabel(tr("SMTP 服务器"));
    smtpDomailLa->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    smtpDomailLa->setBuddy(domainLe);
    emailForm->addRow(smtpDomailLa, domainLe);
    QLabel *smtpPortLa = new QLabel(tr("SMTP 端口"));
    smtpPortLa->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    QCheckBox *useSsl = new QCheckBox(tr("SSL 加密发送"));
    QSpinBox *portSb = new QSpinBox;
    portSb->setKeyboardTracking(false); // #6：逐键提交会写配置并 sync
    connect(portSb, &QSpinBox::valueChanged, this, [this] (int value) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kEmailNotifyEmailPort, value);
    });
    int value = setting.value(core::kEmailNotifyEmailPort,
                         465).value<int>();
    portSb->setMinimum(1);
    portSb->setMaximum(65535);
    portSb->setValue(value);
    portSb->setMinimumWidth(80);
    portSb->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    portSb->setAlignment(Qt::AlignRight);
    smtpPortLa->setBuddy(portSb);
    emailForm->addRow(smtpPortLa, portSb);
    // I86：高级模式 SSL 与端口不强制联动（尊重自定义端口），给出常用端口提示。
    QLabel *sslPortHint = new QLabel(tr("SSL 常用 465；非 SSL 常用 25/587"));
    sslPortHint->setObjectName(QStringLiteral("settingsHint"));
    emailForm->addRow(QString(), sslPortHint);
    sslPortHint->setVisible(advanceRb->isChecked());
    vlayout->addLayout(emailForm);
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
            sslPortHint->show();
            senderLe->setPlaceholderText(tr("需要@xxx后缀"));
        } else {
            domainCB->show();
            smtpDomailLa->hide();
            domainLe->hide();
            smtpPortLa->hide();
            portSb->hide();
            sslPortHint->hide();
            senderLe->setPlaceholderText(tr("不需要@xxx后缀"));
            portSb->setValue(useSsl->isChecked() ? 465 : 25);
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kEmailNotifyAdvanceMode, checked);
        const ConfigData *configData = m_config;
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
        core::ConfigService &setting = m_settings;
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
    connect(keepAuthCodeCB, &QCheckBox::toggled, this, [this, authCodeLe] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kEmailNotifyKeepAuthCode, checked);
        if (checked) {
            // N47：先输入授权码、再勾选"记住"时，输入内容此前只停在编辑框（改为
            // editingFinished 后才写模型/磁盘）。这里把当前文本立即落库，避免
            // 界面显示有码但模型为空、测试发送失败。
            const QString text = authCodeLe->text().trimmed();
            if (!text.isEmpty()) {
                setting.setValue(core::kEmailNotifyAuthCode, text);
            } else {
                setting.remove(core::kEmailNotifyAuthCode);
            }
        } else {
            // 与微信 SendKey 对称：取消"记住"立即清空输入框并删除密文，
            // 避免出现"界面有码、模型为空、测试发送静默失败"的分叉。
            {
                const QSignalBlocker blocker(authCodeLe);
                authCodeLe->clear();
            }
            setting.remove(core::kEmailNotifyAuthCode);
        }
    });
    checked = setting.value(core::kEmailNotifyKeepAuthCode,
                            true).value<bool>();
    keepAuthCodeCB->setChecked(checked);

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
            const QString server = m_settings.smtpServerForDomain(domain);
            if (!server.isEmpty()) {
                core::ConfigService &serverSetting = m_settings;
                serverSetting.setValue(core::kEmailNotifyEmailServer, server);
                domainLe->setText(server);
            }
        }
    }
    QHBoxLayout *hlayout1 = new QHBoxLayout;
    QPushButton *testMail = new QPushButton(tr("测试发送"));
    m_testMailPb = testMail;
    // 邮件会话超时是 15s，这里留 5s 余量兜底，避免回执丢失时按钮永久禁用。
    m_testMailTimer = new QTimer(this);
    m_testMailTimer->setSingleShot(true);
    m_testMailTimer->setInterval(20 * 1000);
    connect(m_testMailTimer, &QTimer::timeout, this, [this]() {
        if (m_testMailPb) {
            m_testMailPb->setEnabled(m_enableCb != nullptr && m_enableCb->isChecked());
            m_testMailPb->setText(tr("测试发送"));
        }
        // M26：超时只代表未在窗口内收到确认回执，不能断言 SMTP 失败。
        setNotifyStatus(emailTestMsgLa, tr("已提交，未能确认送达状态"), "pending");
    });
    connect(testMail, &QPushButton::clicked, this, &NotifySettingsPage::sendTestMail);
    testMail->setToolTip(tr("您稍后将收到主题为'云映状态通知'的邮件"));
    // L63：操作按钮统一右对齐，不再在表单列内居中。
    hlayout1->addStretch();
    hlayout1->addWidget(testMail);
    vlayout->addLayout(hlayout1);

    // M26：按“启用邮件通知”复选框启停本页字段与测试入口，初始态同样生效。
    const QList<QWidget *> fieldWidgets = {
        easyRb, advanceRb, senderLe, domainCB, authCodeLe, authCodeToggle,
        recevierLe, domainLe, useSsl, portSb, keepAuthCodeCB
    };
    const auto refreshEmailEnabled = [this, notifyEmailCB, fieldWidgets]() {
        const bool enabled = notifyEmailCB->isChecked();
        for (QWidget *w : fieldWidgets) {
            w->setEnabled(enabled);
        }
        if (m_testMailPb) {
            const bool busy = m_testMailTimer != nullptr && m_testMailTimer->isActive();
            m_testMailPb->setEnabled(enabled && !busy);
        }
    };
    connect(notifyEmailCB, &QCheckBox::toggled, this, refreshEmailEnabled);
    refreshEmailEnabled();

    vlayout->addStretch();
    hlayout = new QHBoxLayout;
    hlayout->addLayout(vlayout);
    hlayout->addStretch();

    QWidget *widget = new QWidget;
    widget->setLayout(hlayout);
    tab->addTab(widget, tr("邮件通知设置"));
}

bool NotifySettingsPage::validateReceivers(bool reportError)
{
    QStringList receivers;
    QString invalid;
    const QString text = m_receiverLe != nullptr ? m_receiverLe->text() : QString();
    if (!parseReceiversInput(text, receivers, invalid)) {
        if (reportError) {
            if (!invalid.isEmpty()) {
                setNotifyStatus(emailTestMsgLa,
                                tr("收件人地址“%1”格式不正确，请按中英文逗号或分号分隔后重试").arg(invalid),
                                "error");
            } else {
                setNotifyStatus(emailTestMsgLa, tr("请先填写有效的收件人邮箱地址"), "error");
            }
        }
        // 非法新列表不覆盖模型里已保存的旧收件人（仅作常规通知兜底）；
        // sendTestMail 收到 false 直接返回，绝不会静默拿旧列表发测试邮件。
        return false;
    }
    m_settings.setValue(core::kEmailNotifyReceiverMailAddress, receivers);
    // L7：收件人纠错成功后清掉旧红字，不再残留上一次错误。
    if (emailTestMsgLa != nullptr
        && emailTestMsgLa->property("state").toString() == QLatin1String("error")) {
        setNotifyStatus(emailTestMsgLa, tr("收件人地址已保存"), "ok");
    }
    return true;
}

void NotifySettingsPage::schedulePlainEditCommit()
{
    if (m_plainEditTimer != nullptr) {
        m_plainEditTimer->start();
    }
}

void NotifySettingsPage::commitPlainEdits()
{
    if (m_plainEditTimer != nullptr) {
        m_plainEditTimer->stop();
    }
    // 收件人输入框只在不改判错误的前提下静默保存：
    // 防抖触发的合成 editingFinished 会让 validateReceivers() 在地址打到一半时
    // 报“格式不正确”。真正校验留给真实失焦（editingFinished）与测试发送。
    if (m_receiverLe != nullptr) {
        QStringList receivers;
        QString invalid;
        if (parseReceiversInput(m_receiverLe->text(), receivers, invalid)) {
            m_settings.setValue(core::kEmailNotifyReceiverMailAddress, receivers);
        }
    }
    for (QLineEdit *le : {m_senderLe, m_domainLe}) {
        if (le != nullptr) {
            emit le->editingFinished();
        }
    }
}

void NotifySettingsPage::commitPendingEdits()
{
    commitPlainEdits();
    // 授权码是秘密键：仅在关窗时提交一次，避免逐键拉起钥匙串。
    if (m_authCodeLe != nullptr) {
        emit m_authCodeLe->editingFinished();
    }
}

void NotifySettingsPage::sendTestMail()
{
    // 投递交给通知服务，本页只负责触发；发送期间禁用按钮防止并发多封测试邮件。
    if (m_notifications == nullptr) {
        setNotifyStatus(emailTestMsgLa, tr("通知服务未就绪，无法发送测试邮件"), "error");
        return;
    }
    // M26：入口先校验当前收件人编辑框，不把“只在 editingFinished 校验”留给时序。
    if (!validateReceivers(true)) {
        return;
    }
    if (m_authCodeLe != nullptr) {
        const QString code = m_authCodeLe->text().trimmed();
        if (!code.isEmpty()) {
            // 确保当前输入框中的授权码进入内存模型供本次测试使用（不强制落盘）。
            core::ConfigService::ConfigWriteGuard guard;
            m_settings.setValue(core::kEmailNotifyAuthCode, code);
        }
    }
    if (m_testMailPb) {
        m_testMailPb->setEnabled(false);
        m_testMailPb->setText(tr("发送中…"));
    }
    if (m_testMailTimer) {
        m_testMailTimer->start();
    }
    setNotifyStatus(emailTestMsgLa, tr("正在发送测试邮件…"), "pending");
    m_notifications->sendTestMail();
}

void NotifySettingsPage::wireServiceEvents()
{
    // 邮件投递回执由服务发出，这里显示到状态标签并解除测试按钮忙碌态。
    if (m_notifications == nullptr || emailTestMsgLa == nullptr) {
        return;
    }
    // UI-8：按结构化枚举着色，文案微调/翻译不再影响成功与失败判定。
    connect(m_notifications, &app::NotificationService::mailResult, this,
            [this](app::DeliveryState state, const QString &status) {
                const char *visual = state == app::DeliveryState::Success ? "success"
                                   : state == app::DeliveryState::Failure ? "error" : "pending";
                setNotifyStatus(emailTestMsgLa, status, visual);
                if (m_testMailTimer) {
                    m_testMailTimer->stop();
                }
                if (m_testMailPb) {
                    m_testMailPb->setEnabled(m_enableCb != nullptr && m_enableCb->isChecked());
                    m_testMailPb->setText(tr("测试发送"));
                }
            }, Qt::QueuedConnection);
}

} // namespace app
