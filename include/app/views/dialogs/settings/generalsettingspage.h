#ifndef APP_VIEWS_DIALOGS_SETTINGS_GENERALSETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_GENERALSETTINGSPAGE_H

#include "app/views/dialogs/settings/settingspage.h"

#include <QVector>

class QTabWidget;

namespace app {

// 一般设置：车次类型筛选、出发时间区间、时间服务器、提示音乐。
//
// 车型显隐是「筛选」这一组的语义，所以只有本页拥有它：
//   * 勾选框一律经 setTrainTypeVisible() 写入，不直接碰底层向量；
//   * 外部只能通过 visibleTrainTypes() 拿只读快照，不反向读控件状态。
class GeneralSettingsPage : public SettingsPage
{
    Q_OBJECT
public:
    explicit GeneralSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                 app::NotificationService *notifications = nullptr,
                                 QObject *parent = nullptr);

    void build(QTabWidget *tab) override;

    // 车次类型显隐以只读快照交给表格，控件状态不再被外部反向读取。
    QVector<bool> visibleTrainTypes() const;
    // 勾选框唯一的写入口：字头到显隐的映射只在这里维护一次。
    void setTrainTypeVisible(char code, bool visible);

signals:
    // 时间服务器变更后请求主窗口重新对时（应用级动作，不归设置页做）。
    void timeSyncRequested();
    // R1-B5.3：匿名查询由 false 切到 true 时请求组合根做一次引导。
    // 关闭、以及初始化 setChecked 都不发，避免多余的 LEFTTICKETINIT 请求。
    void anonymousQueryEnabled();
    // #12：用户切换外观主题（light/dark/system），组合根应用主题即时生效。
    void appearanceThemeChanged(const QString &mode);
    // M16：车型/时段/同城站筛选变更，主窗口据此重新过滤最近一次结果。
    void filterChanged();

private:
    // 私有状态：外部只能看快照，不能直接改。
    QVector<bool> m_trainTypeShowVec;
    bool m_anonymousQueryEnabled = false;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_GENERALSETTINGSPAGE_H
