#ifndef APP_VIEWS_DIALOGS_SETTINGS_NOTIFYSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_NOTIFYSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <QPointer>

class QLabel;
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

public slots:
    // 「测试发送」按钮：投递动作交给通知服务，本页不自己发。
    void sendTestMail();

private:
    QLabel *emailTestMsgLa = nullptr;
    QPointer<QPushButton> m_testMailPb;
    QTimer *m_testMailTimer = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_NOTIFYSETTINGSPAGE_H
