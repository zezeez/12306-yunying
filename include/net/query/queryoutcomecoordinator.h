#ifndef NET_QUERY_QUERYOUTCOMECOORDINATOR_H
#define NET_QUERY_QUERYOUTCOMECOORDINATOR_H

#include <QList>
#include <QMap>
#include <QString>
#include <functional>

#include "core/selection/analysis_batch.h"
#include "core/domain/train_identify_key.h"

class IOrderFlowService;

namespace net {

// 查票结果命令分派协调器（评审第 7 条）：
// 查票服务只发布 FlowCommands 数据，由本协调器统一决定下单/候补/经停补查的
// 执行顺序、关停作废与异常边界。它只依赖订单流接口与一个经停补查分派回调，
// 不认识 QueryTicket、MidTrainQuery 或 NetworkStack，可独立单测。
//
// 所有调用都发生在网络线程（由 NetworkStack 用 DirectConnection 转进来）：
// 保持同步执行以避免界面往返延迟，但把顺序、失败语义与取消规则集中在一处。
class QueryOutcomeCoordinator
{
public:
    using MidStationRestarter = std::function<void(
        const QList<core::TrainIdentifyKey> &, const QMap<QString, QString> &,
        const QList<QString> &, int)>;
    using ActiveGuard = std::function<bool()>;
    using LogSink = std::function<void(const QString &)>;

    QueryOutcomeCoordinator(IOrderFlowService &orderFlow,
                            MidStationRestarter restarter,
                            ActiveGuard isActive = {},
                            LogSink log = {});

    // 关停时先作废：之后的迟到命令不再触达订单流或经停补查。
    void deactivate();

    // 按 commands.candidateFirst 决定顺序，分发候补/下单/经停补查命令。
    // 单条命令异常被隔离并写 LogSink，不向上穿透到查票回包栈与 Qt 事件循环。
    void dispatch(const core::analysis::FlowCommands &commands);

private:
    void runCandidate(const core::analysis::FlowCommands &commands);
    void runSubmit(const core::analysis::FlowCommands &commands);
    void runGuarded(const QString &name, const std::function<void()> &fn);

    IOrderFlowService &m_orderFlow;
    MidStationRestarter m_restarter;
    ActiveGuard m_isActive;
    LogSink m_log;
    bool m_active = true;
};

} // namespace net

#endif // NET_QUERY_QUERYOUTCOMECOORDINATOR_H
