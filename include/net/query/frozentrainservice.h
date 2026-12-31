#ifndef NET_QUERY_FROZENTRAINSERVICE_H
#define NET_QUERY_FROZENTRAINSERVICE_H

#include <QObject>

#include "net/contracts/ifrozentrainservice.h"

namespace core { class LogBus; }

namespace net {

class QueryProtocolState;

// 冻结车次子域的独立实现：只依赖冻结表权威状态（QueryProtocolState）
// 与日志总线，不再是 QueryTicket 的一部分。构造线程即所属（网络）线程。
class FrozenTrainService : public IFrozenTrainService
{
    Q_OBJECT
public:
    FrozenTrainService(QueryProtocolState &state, core::LogBus &log, QObject *parent = nullptr);
    ~FrozenTrainService() override;

    void requestFrozenTrainSnapshot() override;
    void removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys) override;
    void clearFrozenTrains() override;

private:
    // 网络线程入口护栏：跨线程调用写日志并拒绝（与协议域共用判定实现）。
    bool requireNetworkThread(const char *entry) const;

    QueryProtocolState &m_state;
    core::LogBus &m_log;
};

} // namespace net

#endif // NET_QUERY_FROZENTRAINSERVICE_H
