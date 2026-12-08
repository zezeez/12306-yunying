#ifndef APP_VIEWS_DIALOGS_SETTINGS_CANDIDATESETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_CANDIDATESETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

class QCheckBox;
class QTabWidget;

namespace app {

// 候补设置：候补购票开关、候补日期范围、结束候补时刻。
class CandidateSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit CandidateSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                   app::NotificationService *notifications = nullptr,
                                   QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

    // 候补流程结束时由外部清掉「候补购票」勾选。
    void closeCandidate();

private:
    QCheckBox *candidateCB = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_CANDIDATESETTINGSPAGE_H
