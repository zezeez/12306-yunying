#ifndef APP_UI_WIDGET_STOPSTATIONFLOW_H
#define APP_UI_WIDGET_STOPSTATIONFLOW_H

#include <QObject>
#include <QVariantMap>

class NetHelper;
class ConfigData;
class QWidget;

namespace app {

class TrainTableController;

// 停靠站查询：从表格选中行取车次/出发/到达，异步请求后把结果排成表格弹窗。
// 主窗口只保留“右键菜单 → querySelected()”与“结果 → show()”两条连线。
class StopStationFlow : public QObject
{
    Q_OBJECT

public:
    StopStationFlow(NetHelper *net, ConfigData *config, TrainTableController *table,
                    QWidget *dialogParent, QObject *parent = nullptr);

public slots:
    void querySelected();
    void show(const QVariantMap &data);

private:
    NetHelper *m_net = nullptr;
    ConfigData *m_config = nullptr;
    TrainTableController *m_table = nullptr;
    QWidget *m_dialogParent = nullptr;
};

} // namespace app

#endif // APP_UI_WIDGET_STOPSTATIONFLOW_H
