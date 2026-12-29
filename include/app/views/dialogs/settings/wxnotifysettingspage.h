#ifndef APP_VIEWS_DIALOGS_SETTINGS_WXNOTIFYSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_WXNOTIFYSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <QPointer>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTimer;

namespace app {

// 微信通知设置（Server 酱）：开关、SendKey、测试发送。
//
// 与邮件页一样：投递在通知服务里，本页只编辑配置与显示回执。
class WxNotifySettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit WxNotifySettingsPage(core::ConfigService &settings, const ConfigData *config,
                                  app::NotificationService *notifications = nullptr,
                                  QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

    // 订阅微信投递回执（状态文字显示在标签上）。
    void wireServiceEvents() override;
    // L7：关窗前提交尚未失焦的 SendKey。
    void commitPendingEdits() override;

private:
    QLabel *wxNotifyLabel = nullptr;
    QPointer<QPushButton> m_testPb;
    QTimer *m_testTimer = nullptr;
    QLineEdit *m_sendKeyLe = nullptr;
    QPointer<QCheckBox> m_enableCb;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_WXNOTIFYSETTINGSPAGE_H
