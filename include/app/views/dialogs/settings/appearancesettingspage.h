#ifndef APP_VIEWS_DIALOGS_SETTINGS_APPEARANCESETTINGS_PAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_APPEARANCESETTINGS_PAGE_H

#include "app/views/dialogs/settings/settingspage.h"

class QTabWidget;

namespace app {

// 外观：主题（跟随系统/浅色/深色）与顶栏渐变预设，均以小图预览点选。
// 主题写入 Appearance/Theme；渐变写入 Appearance/TopGradient（none=默认背景）。
class AppearanceSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit AppearanceSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                    app::NotificationService *notifications = nullptr,
                                    QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

signals:
    // 用户切换主题，组合根应用主题即时生效；值 ∈ {light, dark, system}。
    void appearanceThemeChanged(const QString &mode);
    // 用户切换顶栏渐变预设，主窗口把 headerGradient 属性即时落到菜单栏与顶栏。
    void appearanceTopGradientChanged(const QString &presetId);
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_APPEARANCESETTINGS_PAGE_H
