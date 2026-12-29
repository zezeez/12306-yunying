#ifndef CORE_ORDERFLOW_FLOW_MACHINE_H
#define CORE_ORDERFLOW_FLOW_MACHINE_H

#include "core/orderflow/flow_context.h"

#include <QDebug>
#include <QString>

#include <atomic>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace core::orderflow {

// dispatch() 的结果。调用方靠它区分三种情况：没有这条边、正常推进、动作失败。
// 动作失败还要再分两种，因为「是否已经收尾」决定了调用方能不能重复清理：
//   ActionFailedTerminated     动作失败，状态已落到 Failed/Cancelled，终态钩子跑过了；
//   ActionFailedNoTerminalEdge 动作失败，但该状态没有 Failed 边（如从 Succeeded 开新一轮），
//                              状态原地不动、钩子没跑，调用方不能当成已收尾。
// 返回值带 [[nodiscard]]：丢弃它等于把「事件被忽略」和「动作失败」一起吞掉，
// 生产代码统一经控制器收口并记录。
enum class DispatchResult {
    Rejected,                  // 没有这条边（或事件是 None），状态未变
    Accepted,                  // 状态已推进到目标
    ActionFailedTerminated,    // 动作返回 false，状态已落到 Failed，终态钩子已跑
    ActionFailedNoTerminalEdge // 动作返回 false，但该状态没有 Failed 边，状态未变
};

// 一台状态机的策略。机器本身不认识具体枚举：终态是哪几个、失败/取消/重入/重试
// 分别用哪个事件，都由使用方在构造时给出。订单与候补的差别因此只剩「策略 +
// 转移表 + 动作」三样，机器行为（动作失败怎么走、终态钩子什么时候跑、迟到的
// Failed 怎么拒）由这一份实现保证，不会再出现两份复制粘贴后各自漂移。
template <typename State, typename Event>
struct FlowPolicy {
    // 日志里的流程名：订单 / 候补。两种机器的告警要能分辨。
    QString domain;
    // 四个「非活动」状态：isActive() 由它们推导。
    State idleState{};
    State succeededState{};
    State failedState{};
    State cancelledState{};
    // 「本步不推进状态」的事件：派发它一律拒绝。
    Event noneEvent{};
    // 失败事件：动作失败时走它指向的边；它在终态里被拒绝（迟到的失败不再收尾）。
    Event failedEvent{};
    // 开新一轮的事件：canBegin() 由它推导。
    Event beginEvent{};
    // 瞬时失败重试的事件：canRetry() 由它推导。
    Event retryEvent{};
    // 「开新一轮」的事件集合。成功终态没有失败出边，只有指向这些入口的入边
    // 才允许挂动作——那是「开下一轮」的语义，不是普通转移。
    std::vector<Event> entryEvents;
};

// 通用状态机。转移表在构造期固定，运行期只允许给已有边挂动作，不能再改结构。
//
// 三个模板参数分别是状态枚举、事件枚举和本流程的上下文类型：
//   State    状态枚举（订单用 OrderFlowState，候补用 CandidateFlowState）
//   Event    事件枚举（订单用 OrderEvent，候补用 CandidateEvent）
//   Context  边上的动作能读写的数据载体。订单与候补各自一份上下文，
//            类型上就分开了：订单动作拿不到候补的累积数据，反之亦然。
template <typename State, typename Event, typename Context>
class FlowMachine
{
public:
    // 边上的动作：进入目标状态前执行，通过 context 读写本次流程的数据；
    // 返回 false 表示这一步失败，状态机改走失败边。
    using Action = std::function<bool(Context &)>;
    // 进入终态（Failed/Cancelled）时调用一次，用来统一清理计时器、上下文与统计，
    // 并把「为什么失败」一起交出去。已经处在终态时再来的 Failed 事件不会重复触发。
    //
    // 失败类别取自上下文：失败判定处写进去，终态钩子读走。钩子因此是失败事实
    // 的唯一出口——回包解析函数只返回事件，不再各自 emit 失败信号。
    using TerminalHandler = std::function<void(State, core::FailureCategory)>;

    explicit FlowMachine(FlowPolicy<State, Event> policy)
        : m_policy(std::move(policy))
        , m_currentState(static_cast<int>(m_policy.idleState))
    {
    }

    FlowMachine(const FlowMachine &) = delete;
    FlowMachine &operator=(const FlowMachine &) = delete;

    State state() const { return static_cast<State>(m_currentState.load()); }

    // 可任意线程调用：只对 std::atomic 状态做一次 load 后比较。
    bool isActive() const
    {
        const int current = m_currentState.load(std::memory_order_acquire);
        return current != static_cast<int>(m_policy.idleState) &&
               current != static_cast<int>(m_policy.succeededState) &&
               current != static_cast<int>(m_policy.failedState) &&
               current != static_cast<int>(m_policy.cancelledState);
    }

    // 把状态机拉回 Idle。这不是业务事件，是「任务已停止」后的复位，
    // 让上一轮的 Succeeded/Failed 不会影响下一轮判断。
    void reset() { m_currentState = static_cast<int>(m_policy.idleState); }

    // 当前状态能否接受 Begin/Retry。由转移表推导，调用方不再维护一份
    // 「哪些状态是入口」「哪些步骤可重试」的硬编码白名单。
    bool canBegin() const { return hasEdge(state(), m_policy.beginEvent); }
    bool canRetry() const { return hasEdge(state(), m_policy.retryEvent); }

    // 转移表里是否存在 (from, event) 这条边。调用方据此问「现在能不能进这一轮」。
    bool hasEdge(State from, Event event) const
    {
        const auto row = m_transitions.find(from);
        return row != m_transitions.end() && row->second.find(event) != row->second.end();
    }

    // 状态推进的唯一入口。事件决定落点，调用方不再传状态。
    [[nodiscard]] DispatchResult dispatch(Event event, Context &context)
    {
        if (event == m_policy.noneEvent) {
            return DispatchResult::Rejected;
        }
        // 重入守卫：动作里若同步再 dispatch，内层转移会被外层 m_currentState = to 覆盖，
        // 终态钩子甚至可能重复触发；跨轮补发一律走 queued，不允许在动作栈内重入。
        if (m_inDispatch) {
            qWarning() << "Rejected reentrant" << m_policy.domain
                       << "flow dispatch in state" << static_cast<int>(state());
            return DispatchResult::Rejected;
        }
        m_inDispatch = true;
        struct DispatchGuard {
            bool &flag;
            ~DispatchGuard() { flag = false; }
        } guard{m_inDispatch};
        const State from = state();
        // 终态（失败/取消）已经收过尾，迟到的错误回调不再推进状态，
        // 以免同一轮清理被触发第二次。
        if (event == m_policy.failedEvent &&
            (from == m_policy.failedState || from == m_policy.cancelledState)) {
            qWarning() << "Ignored" << m_policy.domain
                       << "flow Failed event in terminal state" << static_cast<int>(from);
            return DispatchResult::Rejected;
        }
        const auto row = m_transitions.find(from);
        if (row == m_transitions.end() || row->second.find(event) == row->second.end()) {
            qWarning() << "Rejected" << m_policy.domain << "flow event"
                       << static_cast<int>(event) << "in state" << static_cast<int>(from);
            return DispatchResult::Rejected;
        }
        return enter(from, event, row->second.at(event), context);
    }

    // 给转移表里已有的 (from, event) 边挂动作。
    // 动作以「触发事件」为键，而不是只用 (from, to)：同一个目标状态可能由不同事件到达
    // （例如 Idle 的 Begin 与 Succeeded 的重入 Begin 都落到 CheckingUser），
    // 只按状态对挂动作会把两种语义混成一份实现。
    bool setAction(State from, Event event, State to, const Action &action)
    {
        if (!action) {
            qWarning() << "Rejected empty" << m_policy.domain << "flow action"
                       << static_cast<int>(from) << "-" << static_cast<int>(event)
                       << "-> " << static_cast<int>(to);
            return false;
        }
        const auto row = m_transitions.find(from);
        if (row == m_transitions.end() || row->second.find(event) == row->second.end() ||
            row->second.at(event) != to) {
            qWarning() << "Rejected" << m_policy.domain << "flow action on unknown edge"
                       << static_cast<int>(from) << "-" << static_cast<int>(event)
                       << "-> " << static_cast<int>(to);
            return false;
        }
        if (!canAttachAction(from, to)) {
            return false;
        }
        m_actions[std::make_pair(from, event)] = action;
        return true;
    }

    // 便捷重载：from 到 to 在转移表里只由唯一一个事件触发时，等价于显式传入该事件；
    // 有多个事件都能到达同一个 to 时拒绝注册（有歧义就不能替调用方猜），
    // 这样漏写事件的注册会在启动期而不是运行期暴露。
    bool setAction(State from, State to, const Action &action)
    {
        // 找出 from 上所有能到达 to 的事件。只有唯一一个时才能确定动作挂在哪条边上；
        // 多个事件共享同一个目标时这里拒绝，逼调用方用带事件的重载写明语义。
        std::vector<Event> events;
        const auto row = m_transitions.find(from);
        if (row != m_transitions.end()) {
            for (const auto &edge : row->second) {
                if (edge.second == to) {
                    events.push_back(edge.first);
                }
            }
        }
        if (events.empty()) {
            qWarning() << "Rejected" << m_policy.domain << "flow action on unknown edge"
                       << static_cast<int>(from) << "->" << static_cast<int>(to);
            return false;
        }
        if (events.size() > 1) {
            qWarning() << "Rejected" << m_policy.domain << "flow action on ambiguous edge"
                       << static_cast<int>(from) << "->" << static_cast<int>(to) << "-"
                       << int(events.size()) << "events reach it; name the event explicitly";
            return false;
        }
        return setAction(from, events.front(), to, action);
    }

    // 终态清理钩子：失败与取消都从这里出去，各处理函数不再自己做清理。
    void setTerminalHandler(const TerminalHandler &handler) { m_terminalHandler = handler; }

protected:
    void addTransition(State from, Event event, State to) { m_transitions[from][event] = to; }

    State targetOf(State from, Event event) const
    {
        const auto row = m_transitions.find(from);
        if (row == m_transitions.end()) {
            return from;
        }
        const auto edge = row->second.find(event);
        if (edge == row->second.end()) {
            return from;
        }
        return edge->second;
    }

private:
    DispatchResult enter(State from, Event event, State to, Context &context)
    {
        // 终态边不带动作；其余边（含 Self 边，如候补排队重试）先执行动作，动作失败改走失败边。
        // 动作以 (from, event) 为键：同一个目标状态可由不同事件到达，按状态对查会串用实现。
        if (to != m_policy.failedState && to != m_policy.cancelledState) {
            const auto action = m_actions.find(std::make_pair(from, event));
            if (action != m_actions.end() && !action->second(context)) {
                qWarning() << m_policy.domain << "flow action failed"
                           << static_cast<int>(from) << "-" << static_cast<int>(event)
                           << "-> " << static_cast<int>(to);
                const State failed = targetOf(from, m_policy.failedEvent);
                if (failed == from) {
                    // Succeeded 这类状态没有失败边，动作失败只能报告给调用方，状态不变。
                    qWarning() << m_policy.domain
                               << "flow action failed but state has no Failed edge"
                               << static_cast<int>(from);
                    return DispatchResult::ActionFailedNoTerminalEdge;
                }
                m_currentState = failed;
                notifyTerminal(from, failed, context);
                return DispatchResult::ActionFailedTerminated;
            }
        }
        m_currentState = to;
        notifyTerminal(from, to, context);
        return DispatchResult::Accepted;
    }

    void notifyTerminal(State from, State to, Context &context)
    {
        if (to != m_policy.failedState && to != m_policy.cancelledState) {
            return;
        }
        // 只清理一次：已经在终态里（Failed 又来 Failed、取消后又补一个 Failed）
        // 说明这轮流程早就收过尾了，重复清理会让统计翻倍。
        if (from == to || from == m_policy.failedState || from == m_policy.cancelledState) {
            return;
        }
        if (m_terminalHandler) {
            // 失败类别由失败判定处写进上下文：钩子读走它，失败的事实只有这一个出口。
            // 取消不是失败：终态事实里不带类别，界面不会把用户主动停止当成失败。
            const core::FailureCategory category =
                (to == m_policy.cancelledState) ? core::FailureCategory::None
                                                 : context.failureCategory;
            m_terminalHandler(to, category);
        }
    }

    // 把 from 经 event 到 to 的边挂上动作前的全部校验，返回是否允许注册。
    bool canAttachAction(State from, State to) const
    {
        // 有失败出边的状态：动作失败有地方去，正常放行。
        if (targetOf(from, m_policy.failedEvent) != from) {
            return true;
        }
        // 失败/取消终态本身也允许挂动作（从它们出发可以开下一轮）。
        if (from == m_policy.failedState || from == m_policy.cancelledState) {
            return true;
        }
        // 成功终态没有失败出边：只允许「开新一轮」的入边。动作失败时状态留在成功态，
        // 调用方拿到 ActionFailedNoTerminalEdge 即可，不能因为护栏而把这条边丢掉。
        if (from == m_policy.succeededState) {
            for (const Event entry : m_policy.entryEvents) {
                if (targetOf(from, entry) == to) {
                    return true;
                }
            }
        }
        qWarning() << "Rejected" << m_policy.domain
                   << "flow action on a state without Failed edge"
                   << static_cast<int>(from) << "->" << static_cast<int>(to);
        return false;
    }

    FlowPolicy<State, Event> m_policy;
    std::map<State, std::map<Event, State>> m_transitions;
    std::map<std::pair<State, Event>, Action> m_actions;
    TerminalHandler m_terminalHandler;
    std::atomic<int> m_currentState;
    bool m_inDispatch = false;
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_MACHINE_H
