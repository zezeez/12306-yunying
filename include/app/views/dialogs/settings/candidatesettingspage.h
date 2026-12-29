#ifndef APP_VIEWS_DIALOGS_SETTINGS_CANDIDATESETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_CANDIDATESETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <functional>

class QCheckBox;
class QComboBox;
class QTabWidget;

namespace app {

// 候补设置：候补购票开关与候补参数（优先/强制/日期范围/结束时刻）。
// 开关是本页的唯一控制方；清单只展示状态。
class CandidateSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit CandidateSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                   app::NotificationService *notifications = nullptr,
                                   QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

signals:
    // 开关变了，主窗口据此刷新抢票清单里的只读状态。
    void optionalSettingChanged();

private:
    bool candidateEnabled() const;

    // build() 内捕获本页控件的刷新闭包；勾选框切换后同步启用态。
    std::function<void()> m_refreshEnabled;
    QCheckBox *candidateCB = nullptr;
    QComboBox *m_candidateTimeCb = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_CANDIDATESETTINGSPAGE_H
