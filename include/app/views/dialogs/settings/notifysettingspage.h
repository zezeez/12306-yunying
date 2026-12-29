#ifndef APP_VIEWS_DIALOGS_SETTINGS_NOTIFYSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_NOTIFYSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <QPointer>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTimer;

namespace app {

// 邮件通知设置：收件人、发件人、授权码、SMTP 服务器、测试发送。
//
// 投递本身在 app::NotificationService 里，本页只编辑配置并触发测试发送；
// 发送结果由服务回执，本页只把回执显示到标签上。
class NotifySettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit NotifySettingsPage(core::ConfigService &settings, const ConfigData *config,
                                app::NotificationService *notifications = nullptr,
                                QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

    // 订阅邮件投递回执（状态文字显示在标签上）。
    void wireServiceEvents() override;
    // L7：关窗前提交尚未失焦的文本字段。
    void commitPendingEdits() override;

public slots:
    // 「测试发送」按钮：投递动作交给通知服务，本页不自己发。
    void sendTestMail();

private:
    // 解析并校验收件人输入；valid 时写入配置，非法时不覆盖已有非空列表。
    bool validateReceivers(bool reportError);
    void commitPlainEdits();
    void schedulePlainEditCommit();

    QLabel *emailTestMsgLa = nullptr;
    QPointer<QPushButton> m_testMailPb;
    QTimer *m_testMailTimer = nullptr;
    QTimer *m_plainEditTimer = nullptr;   // L7：非秘密文本字段去抖保存
    QLineEdit *m_receiverLe = nullptr;
    QLineEdit *m_senderLe = nullptr;
    QLineEdit *m_domainLe = nullptr;
    QLineEdit *m_authCodeLe = nullptr;
    QPushButton *m_authCodeToggle = nullptr;  // I86：授权码显示/隐藏，与微信页对称
    QCheckBox *m_enableCb = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_NOTIFYSETTINGSPAGE_H
