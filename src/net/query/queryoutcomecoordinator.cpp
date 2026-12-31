#include "net/query/queryoutcomecoordinator.h"

#include "net/contracts/iorderflowservice.h"

#include <exception>
#include <utility>

namespace net {

QueryOutcomeCoordinator::QueryOutcomeCoordinator(IOrderFlowService &orderFlow,
                                                 MidStationRestarter restarter,
                                                 ActiveGuard isActive,
                                                 LogSink log)
    : m_orderFlow(orderFlow)
    , m_restarter(std::move(restarter))
    , m_isActive(std::move(isActive))
    , m_log(std::move(log))
{
}

void QueryOutcomeCoordinator::deactivate()
{
    m_active = false;
}

void QueryOutcomeCoordinator::runGuarded(const QString &name, const std::function<void()> &fn)
{
    // 一条命令的异常不得穿过查票回包栈（Qt 事件循环会因此中止进程），
    // 也不应阻止同轮后续命令按既定顺序收尾。
    try {
        fn();
    } catch (const std::exception &e) {
        if (m_log) {
            m_log(QStringLiteral("查票结果命令 %1 异常：%2").arg(name, QString::fromUtf8(e.what())));
        }
    } catch (...) {
        if (m_log) {
            m_log(QStringLiteral("查票结果命令 %1 发生未知异常").arg(name));
        }
    }
}

void QueryOutcomeCoordinator::runCandidate(const core::analysis::FlowCommands &commands)
{
    runGuarded(QStringLiteral("候补席别"), [&]() {
        for (QChar code : commands.candidateSeatTypes) {
            m_orderFlow.addCandidateSeatType(code);
        }
    });
    if (commands.hasCandidateEntry) {
        runGuarded(QStringLiteral("候补入队"), [&]() {
            m_orderFlow.candidateEntry(commands.candidateEntry);
        });
    }
}

void QueryOutcomeCoordinator::runSubmit(const core::analysis::FlowCommands &commands)
{
    if (commands.hasSubmit) {
        runGuarded(QStringLiteral("提交订单"), [&]() {
            m_orderFlow.submitFromQuery(
                commands.submitDraft, commands.submitSeatType,
                commands.submitSeats, commands.submitBedLow,
                commands.submitBedMiddle, commands.submitBedHigh);
        });
    }
    if (commands.hasMidStationRequery && m_restarter) {
        runGuarded(QStringLiteral("经停补查"), [&]() {
            m_restarter(commands.midSelectedTrains, commands.midTrainNoMap,
                        commands.midSelectedSeatTypes, commands.midPassengerCount);
        });
    }
}

void QueryOutcomeCoordinator::dispatch(const core::analysis::FlowCommands &commands)
{
    // 单一关停判活入口：deactivate() 与 NetworkStack 的 m_shutdown 任一作废
    // 都使这条链整体停止，不再把取消规则分散在查询/订单两条调用链上。
    if (!m_active || (m_isActive && !m_isActive())) {
        return;
    }
    // 顺序与既有 presenter 约定一致：候补优先时先候补，否则先选车。
    if (commands.candidateFirst) {
        runCandidate(commands);
        runSubmit(commands);
    } else {
        runSubmit(commands);
        runCandidate(commands);
    }
}

} // namespace net
