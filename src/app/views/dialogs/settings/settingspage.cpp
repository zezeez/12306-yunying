#include "app/views/dialogs/settings/settingspage.h"

namespace app {

SettingsPage::SettingsPage(core::ConfigService &settings, const ConfigData *config,
                           app::NotificationService *notifications, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_config(config)
    , m_notifications(notifications)
{
}

SettingsPage::~SettingsPage() = default;

void SettingsPage::wireServiceEvents()
{
}

} // namespace app
