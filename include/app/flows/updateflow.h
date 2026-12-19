#ifndef APP_UI_WIDGET_UPDATEFLOW_H
#define APP_UI_WIDGET_UPDATEFLOW_H

#include <QObject>
#include <QString>

#include "app/flows/flow_signals.h"
#include "core/protocol/updateinfo.h"

class IUpgradeController;

namespace app {

// 版本更新：解析 /support 返回的状态，把"要不要更新"作为意图交给 view，
// 用户确认后才通过窄接口让 UpgradeManager 下载。流程不创建对话框。
class UpdateFlow : public QObject
{
    Q_OBJECT

public:
    explicit UpdateFlow(IUpgradeController *upgrade, QObject *parent = nullptr);
    // 用户点过"更新"之后的下载准备（也供菜单/自动流程调用）。
    void confirm();
    // /support 更新信息到达。载荷已经是 core::UpdateInfo：流程不再自己判
    // status 分支、不再自己摸 verInfo 里的字段。
    void showUpdateInfo(const core::UpdateInfo &info);

signals:
    void confirmationRequested(const QString &title, const QString &question,
                               FlowPromptStyle style, const FlowConfirmation &onYes);
    void errorOccurred(const QString &title, const QString &message);

private:
    IUpgradeController *m_upgrade = nullptr;
    // 版本确认框的 single-flight：重复回包不得改写控制器字段或再弹一次框。
    bool m_confirmationPending = false;
};

} // namespace app

#endif // APP_UI_WIDGET_UPDATEFLOW_H
