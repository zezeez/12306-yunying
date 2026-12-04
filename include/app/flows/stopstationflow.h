#ifndef APP_UI_WIDGET_STOPSTATIONFLOW_H
#define APP_UI_WIDGET_STOPSTATIONFLOW_H

#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <functional>

namespace net { class NetworkExecutor; }
class IQueryService;
class ConfigData;

namespace app {

// 停靠站查询：取选中行 → 发请求 → 把结果作为意图交给 view 渲染。
// 表格读取通过窄回调注入，流程本身不认识 QTableView/QDialog。
class StopStationFlow : public QObject
{
    Q_OBJECT

public:
    using SelectionReader = std::function<QStringList()>;

    StopStationFlow(net::NetworkExecutor *executor, IQueryService *query, ConfigData *config,
                    QObject *parent = nullptr);
    // 返回车次、出发站、到达站三个数据字段；由持有表格的控制器提供。
    void setSelectionReader(SelectionReader reader);

public slots:
    void querySelected();
    void show(const QVariantMap &data);

signals:
    void stopStationResultReady(const QString &title, const QVariantMap &data);

private:
    net::NetworkExecutor *m_executor = nullptr;
    IQueryService *m_query = nullptr;
    ConfigData *m_config = nullptr;
    SelectionReader m_selectionReader;
};

} // namespace app

#endif // APP_UI_WIDGET_STOPSTATIONFLOW_H
