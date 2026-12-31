#include "net/query/frozentrainservice.h"

#include <QSet>

#include "core/domain/literals.h"
#include "net/common/protocolclient.h"
#include "net/net_meta_types.h"
#include "net/query/queryprotocolstate.h"

namespace net {

FrozenTrainService::FrozenTrainService(QueryProtocolState &state, core::LogBus &log,
                                       QObject *parent)
    : IFrozenTrainService(parent)
    , m_state(state)
    , m_log(log)
{
    net::registerNetMetaTypes();
    // 冻结表的所有变化（下单侧新增、1Hz 到期移除、手动解冻）都经这个回调
    // 转成跨线程值快照信号；订阅者只有本服务一个。
    m_state.setFrozenChangedNotifier([this]() {
        emit frozenTrainsUpdated(m_state.frozenTrain().remainingSnapshot());
    });
}

FrozenTrainService::~FrozenTrainService()
{
    m_state.setFrozenChangedNotifier(nullptr);
}

bool FrozenTrainService::requireNetworkThread(const char *entry) const
{
    return net::requireNetworkThread(this, entry, "FrozenTrainService", m_log);
}

void FrozenTrainService::requestFrozenTrainSnapshot()
{
    if (!requireNetworkThread("requestFrozenTrainSnapshot")) {
        return;
    }
    emit frozenTrainsUpdated(m_state.frozenTrain().remainingSnapshot());
}

void FrozenTrainService::removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys)
{
    if (!requireNetworkThread("removeFrozenTrains")) {
        return;
    }
    // 键去重：同一键在一次手动解冻里只删一次，避免重复广播相同快照。
    QSet<core::TrainIdentifyKey> uniqueKeys;
    for (const core::TrainIdentifyKey &key : trainKeys) {
        uniqueKeys.insert(key);
    }
    for (const core::TrainIdentifyKey &key : uniqueKeys) {
        m_state.removeFrozenTrain(key);
    }
}

void FrozenTrainService::clearFrozenTrains()
{
    if (!requireNetworkThread("clearFrozenTrains")) {
        return;
    }
    m_state.clearFrozenTrains();
}

} // namespace net
