#ifndef APP_FLOW_VIEW_H
#define APP_FLOW_VIEW_H

#include <QObject>
#include <QString>

#include "app/flows/flow_signals.h"
#include "core/protocol/stopstation.h"

class QWidget;
class LoginDialog;
class ConfigData;
namespace core { class ConfigService; }
class ILoginService;
namespace net { class NetworkExecutor; }

namespace app {

// 所有 flow 共用的渲染出口：登录页、确认框、错误框、停靠站表格、版本说明。
// Flow 只发意图信号并带一个回调，这里负责控件、样式与用户选择回传。
// 单测不需要这个类——假 view 直接接 flow 的信号即可。
class FlowView : public QObject
{
    Q_OBJECT

public:
    FlowView(net::NetworkExecutor *executor, ILoginService *login, const ConfigData *config,
             core::ConfigService &configService, QWidget *window, QObject *parent = nullptr);

public slots:
    void showConfirmation(const QString &title, const QString &question,
                          FlowPromptStyle style, const FlowConfirmation &onYes);
    void showError(const QString &title, const QString &message);
    void setUpLoginPage();
    void showLoginPage(bool show);
    void showStopStationTable(const QString &title, const core::StopStationTable &stopTable);

signals:
    // 抢票确认与运行期错误走结果区非模态条，不再 exec() 阻塞界面。
    void inlineConfirmationRequested(const QString &title, const QString &question,
                                     FlowPromptStyle style, const FlowConfirmation &onYes);
    void inlineErrorRequested(const QString &title, const QString &message);

private:
    void showVersionDialog(const QString &title, const QString &message,
                           const FlowConfirmation &onYes);

    QWidget *m_window = nullptr;
    LoginDialog *m_loginDialog = nullptr;
    // F31：停靠站表格走模态 exec()，而回包链仍在同一线程的事件循环里推进；
    // 没有这道闸门时重复回包会叠加嵌套 exec()，关闭一层后还有多层待处理。
    bool m_stopStationDialogOpen = false;
};

} // namespace app

#endif // APP_FLOW_VIEW_H
