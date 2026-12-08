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
}

void StopStationFlow::setSelectionReader(SelectionReader reader)
{
    m_selectionReader = std::move(reader);
}

void StopStationFlow::querySelected()
{
    if (!m_selectionReader) {
        return;
    }
    const QStringList args = m_selectionReader();
    if (args.size() != 3) {
        return;
    }
    if ((*m_config).getUserConfig().tourDate.isEmpty()) {
        return;
    }
    QList<QString> queryArgs = args;
    queryArgs.push_back((*m_config).getUserConfig().tourDate);
    m_executor->post([query = m_query, queryArgs]() {
        query->queryTrainStopStation(queryArgs, EQUERYSTOPSTATIONSHOW);
    });
}

void StopStationFlow::show(const core::StopStationTable &stopTable)
{
    if (stopTable.isEmpty()) {
        return;
    }
    emit stopStationResultReady(_("停靠站信息"), stopTable);
}

} // namespace app
