#include "app/flows/stopstationflow.h"

#include "core/config/configdata.h"
#include "core/domain/literals.h"
#include "core/domain/user_config.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"

namespace app {

StopStationFlow::StopStationFlow(net::NetworkExecutor *executor, IQueryService *query, const ConfigData *config,
                                 QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_query(query)
    , m_config(config)
{
    // P1-18：网络侧失败事实转成界面可显示的反馈，并顺便清掉在途态。
    // 该信号由 QueryTicket 在网络线程 emit，Qt 自动队列到本对象所在线程。
    connect(query, &IQueryService::stopStationFailed, this, [this](const QString &reason) {
        settleQuery();
        emit failure(reason);
    });
}

void StopStationFlow::settleQuery()
{
    if (!m_queryInFlight) {
        return;
    }
    m_queryInFlight = false;
    emit queryBusyChanged(false);
}

void StopStationFlow::setSelectionReader(SelectionReader reader)
{
    m_selectionReader = std::move(reader);
}

void StopStationFlow::querySelected()
{
    // 在途时不重复发请求，也不把忙态当成失败；用独立轻提示告知用户（L11）。
    if (m_queryInFlight) {
        emit busyNotice(_("停靠站信息查询中，请稍候再试"));
        return;
    }
    if (!m_selectionReader) {
        emit failure(_("无法读取当前选择，请重新选择车次"));
        return;
    }
    const QStringList args = m_selectionReader();
    if (args.size() != 3) {
        emit failure(_("请先在结果表中选择一趟车次"));
        return;
    }
    if ((*m_config).getUserConfig().tourDate.isEmpty()) {
        emit failure(_("请先选择乘车日期"));
        return;
    }
    QList<QString> queryArgs = args;
    queryArgs.push_back((*m_config).getUserConfig().tourDate);
    m_queryInFlight = true;
    emit queryBusyChanged(true);
    m_executor->post([query = m_query, queryArgs]() {
        query->queryTrainStopStation(queryArgs, EQUERYSTOPSTATIONSHOW);
    });
}

void StopStationFlow::show(const core::StopStationTable &stopTable)
{
    settleQuery();
    if (stopTable.isEmpty()) {
        emit failure(_("未查询到该车次的停靠站信息"));
        return;
    }
    emit stopStationResultReady(_("停靠站信息"), stopTable);
}

} // namespace app
