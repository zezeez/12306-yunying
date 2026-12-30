#ifndef APP_VIEWS_DIALOGS_SETTINGS_GENERALSETTINGS_PAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_GENERALSETTINGS_PAGE_H

#include "app/views/dialogs/settings/settingspage.h"

class QTabWidget;

namespace app {

// 一般设置：时间同步、提示音乐、外观主题与匿名查询。
//
// 筛选条件（车型显隐、过滤同城站、出发时间区间）已移出本页，
// 由独立对话框 FilterDialog 承载。
class GeneralSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit GeneralSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                 app::NotificationService *notifications = nullptr,
                                 QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

signals:
    // 时间服务器变更后请求主窗口重新对时（应用级动作，不归设置页做）。
    void timeSyncRequested();
    // R1-B5.3：匿名查询由 false 切到 true 时请求组合根做一次引导。
    // 关闭、以及初始化 setChecked 都不发，避免多余的 LEFTTICKETINIT 请求。
    void anonymousQueryEnabled();
    // #12：用户切换外观主题（light/dark/system），组合根应用主题即时生效。
    void appearanceThemeChanged(const QString &mode);

private:
    bool m_anonymousQueryEnabled = false;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_GENERALSETTINGS_PAGE_H
