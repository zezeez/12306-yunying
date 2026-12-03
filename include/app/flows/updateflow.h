#ifndef APP_UI_WIDGET_UPDATEFLOW_H
#define APP_UI_WIDGET_UPDATEFLOW_H

#include <QObject>
#include <QVariantMap>

#include "app/services/upgrademanager.h"

namespace net { class NetworkExecutor; }
class ISupportService;
class QWidget;

namespace app {

// 版本更新：解析 /support 返回的状态，弹版本说明，用户确认后交给 UpgradeManager 下载。
// 主窗口只负责把这个对象放进构造与连线，不再持有版本对话框。
class UpdateFlow : public QObject
{
    Q_OBJECT

public:
    UpdateFlow(net::NetworkExecutor *executor, ISupportService *support, QWidget *dialogParent, QObject *parent = nullptr);
    // 用户点过“更新”之后的下载准备（也供菜单/自动流程调用）。
    void confirm();
    // /support 更新信息到达（由主窗口把 SupportClient 的信号接到这里）。
    void showUpdateInfo(const QVariantMap &varMap);

private:
    net::NetworkExecutor *m_executor = nullptr;
    ISupportService *m_support = nullptr;
    QWidget *m_dialogParent = nullptr;
    UpgradeManager m_upgrade;
};

} // namespace app

#endif // APP_UI_WIDGET_UPDATEFLOW_H
