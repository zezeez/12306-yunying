#ifndef APP_UI_WIDGET_STOPSTATIONFLOW_H
#define APP_UI_WIDGET_STOPSTATIONFLOW_H

#include <QObject>
#include <QStringList>

#include <functional>

#include "core/protocol/stopstation.h"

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

    StopStationFlow(net::NetworkExecutor *executor, IQueryService *query, const ConfigData *config,
                    QObject *parent = nullptr);
    // 返回车次、出发站、到达站三个数据字段；由持有表格的控制器提供。
    void setSelectionReader(SelectionReader reader);
    bool isBusy() const { return m_queryInFlight; }

public slots:
    void querySelected();
    // 经停站表已就绪：载荷是 core::StopStationTable，流程不再解析协议字符串。
    void show(const core::StopStationTable &stopTable);

signals:
    void stopStationResultReady(const QString &title, const core::StopStationTable &stopTable);
    // P1-18：四种静默路径都给出非模态反馈；在途状态供界面显示加载态。
    void failure(const QString &reason);
    // L11：在途重复点击的轻提示，与真实失败分开，避免把忙态误计成失败。
    void busyNotice(const QString &reason);
    void queryBusyChanged(bool busy);

private:
    // P1-18：统一收口在途状态，成功/失败/空结果都走这里清忙态，避免漏清。
    void settleQuery();

    net::NetworkExecutor *m_executor = nullptr;
    IQueryService *m_query = nullptr;
    const ConfigData *m_config = nullptr;
    SelectionReader m_selectionReader;
    bool m_queryInFlight = false;
};

} // namespace app

#endif // APP_UI_WIDGET_STOPSTATIONFLOW_H
