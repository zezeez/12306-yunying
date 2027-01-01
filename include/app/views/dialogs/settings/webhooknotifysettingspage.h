#ifndef APP_VIEWS_DIALOGS_SETTINGS_WEBHOOKNOTIFYSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_WEBHOOKNOTIFYSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <QPointer>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTimer;

namespace app {

// Webhook 通知设置：开关、地址、消息格式、测试发送。
//
// 投递在 app::NotificationService 里（网络线程经 ISupportService 发出 POST），
// 本页只编辑配置并显示回执；地址内通常携带机器人令牌，按秘密字段处理。
class WebhookNotifySettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit WebhookNotifySettingsPage(core::ConfigService &settings, const ConfigData *config,
                                       app::NotificationService *notifications = nullptr,
                                       QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

    // 订阅 Webhook 投递回执（状态文字显示在标签上）。
    void wireServiceEvents() override;
    // 关窗前提交尚未失焦的地址。
    void commitPendingEdits() override;

private:
    QLabel *m_statusLabel = nullptr;
    QPointer<QPushButton> m_testPb;
    QTimer *m_testTimer = nullptr;
    QLineEdit *m_urlLe = nullptr;
    QPointer<QCheckBox> m_enableCb;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_WEBHOOKNOTIFYSETTINGSPAGE_H
