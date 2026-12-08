#ifndef APP_VIEWS_DIALOGS_SETTINGS_PAYSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_PAYSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

class QTabWidget;

namespace app {

// 支付设置：是否主动唤起支付页面、支付方式（点选银行图标）。
//
// 支付通道本身在 net/pay 里，本页只编辑配置。
class PaySettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit PaySettingsPage(core::ConfigService &settings, const ConfigData *config,
                             app::NotificationService *notifications = nullptr,
                             QObject *parent = nullptr);

    void build(QTabWidget *tab) override;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_PAYSETTINGSPAGE_H
