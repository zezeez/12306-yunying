#ifndef APP_VIEWS_DIALOGS_SETTINGS_GRABSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_GRABSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QRadioButton;
class QTabWidget;
class QTimeEdit;

namespace app {

// 抢票设置：定时抢票、自动冻结、学生票、刷票模式、接受增开列车。
//
// 这一页只让用户选模式，代码不改写模式：轮询节奏（EFASTINTERVAL 等）
// 的枚举只在 core/domain/grab_setting.h 里定义，页面只负责落盘选择结果。
class GrabSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit GrabSettingsPage(core::ConfigService &settings, const ConfigData *config,
                              app::NotificationService *notifications = nullptr,
                              QObject *parent = nullptr);

    void build(QTabWidget *tab) override;
    // M6：定时排队/抢票中同步锁定提示，避免改了配置却不生效。
    void setFixedTimeLocked(bool pending, bool grabbing);

private:
    // 四个轮询节奏单选按钮，名称沿用旧 SettingDialog 的叫法。
    QRadioButton *shortRb = nullptr;
    QRadioButton *randomRb = nullptr;
    QRadioButton *fastIntervalRb = nullptr;
    QRadioButton *customRb = nullptr;
    QCheckBox *m_fixedTimeCb = nullptr;
    QComboBox *m_fixedTimeDateCb = nullptr;
    QTimeEdit *m_fixedTimeEdit = nullptr;
    QGroupBox *m_fixedTimeOptimizeGroup = nullptr;
    QLabel *m_fixedTimeLockHint = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_GRABSETTINGSPAGE_H
