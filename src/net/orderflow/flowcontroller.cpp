#include "net/orderflow/flowcontroller.h"

#include "core/domain/literals.h"
#include "core/session/sessiondata.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/query/queryprotocolstate.h"

FlowController::FlowController(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                               SessionData &session, net::QueryProtocolState &state,
                               ILoginService &login, IQueryService &query, IPayService &pay)
    : net::ProtocolClient(http, metrics, log),
      sessionData(session),
      m_state(state),
      m_login(login),
      m_query(query),
      m_pay(pay)
{
}

FlowController::~FlowController() = default;

net::ProtocolClient::ConfigSnapshot FlowController::configFor(const core::orderflow::FlowContext &context) const
{
    // 一轮流程只冻结一次配置：流程内的每个步骤都读同一份快照，
    // 用户中途改设置不会让后半段换成新值。只有流程还没开始时才回落到实时配置。
    if (context.config) {
        return context.config;
    }
    return configSnapshot();
}

FlowController::CheckDecision FlowController::classifyCheckFailure(core::orderflow::FlowStrategy& strategy,
                                                                   core::orderflow::FlowContext& context,
                                                                   const core::ReplyResult& check, const char* stageKey,
                                                                   bool retryable, const QString& stageName,
                                                                   const std::function<void()>& retryAction)
{
    if (check.isOk()) {
        return CheckDecision::Proceed;
    }
    const QString category = QString::fromLatin1(core::failureCategoryName(check.category));
    // L48：步骤失败写入结构化 Error 级别，原始类别 token 仅留在日志供诊断。
    logMessage(_("%1步骤[%2]失败：%3 / %4%5")
                   .arg(strategy.domain(), stageName,
                        QString::fromLatin1(core::replyKindName(check.kind)),
                        category,
                        check.detail.isEmpty() ? QString() : _("（%1）").arg(check.detail)),
               core::LogBus::LevelError);

    // 重定向只是"本次响应不算数"，不是失败；最终响应会回到同一个 handler。
    if (check.isRedirect()) {
        return CheckDecision::Defer;
    }
    // B6：进入任何失败收尾（重试或终态）前先撤销轮询表。过去只有个别回包
    // 分支手动停表，status==-1 / data.isEmpty() 这类瞬时失败会让重试定时器
    // 与轮询计时器并存，同一阶段两套请求同时消耗重试预算。
    strategy.stopPollTimer();
    if (!check.isRetryable()) {
        recordFailure(context, check.category, check.detail);
        return CheckDecision::Fail;
    }
    if (!retryable) {
        // 提交/确认/整批重查已经把数据写到服务端：超时可能是"请求成功但回包丢了"，
        // 盲目重发会重复下单，只能终止并提示去官网核对。能否重试由状态机的
        // Retry 出边决定，不再是调用点传进来的布尔参数。
        logMessage(_("%1步骤[%2]有副作用，瞬时失败后不自动重试，请到12306核对订单状态")
                       .arg(strategy.domain(), stageName));
        recordFailure(context, check.category, check.detail);
        return CheckDecision::Fail;
    }
    if (!strategy.consumeRetryBudget(context, stageKey)) {
        logMessage(_("%1步骤[%2]瞬时失败已重试 %3 次，停止本轮流程")
                       .arg(strategy.domain(), stageName)
                       .arg(strategy.retryPolicy().maxAttempts));
        recordFailure(context, check.category, check.detail);
        return CheckDecision::Fail;
    }
    const int attempt = strategy.currentAttempt(context, stageKey);
    strategy.scheduleRetry(strategy.retryPolicy().delayMs(attempt), retryAction);
    return CheckDecision::Defer;
}

core::ReplyResult FlowController::classifyBusinessReply(const core::ReplyResult &check,
                                                        const QString &message)
{
    core::ReplyResult base = check;
    base.kind = core::ReplyKind::BusinessError;
    if (message.contains(_("重新登录")) || message.contains(_("登陆状态")) ||
        message.contains(_("未登陆")) || message.contains(_("未登录"))) {
        return base.withCategory(core::FailureCategory::SessionExpired, message);
    }
    if (message.contains(_("系统忙")) || message.contains(_("稍后再试")) ||
        message.contains(_("请重试")) || message.contains(_("未查询到订单结果"))) {
        return base.withCategory(core::FailureCategory::Transient, message);
    }
    return base.withCategory(core::FailureCategory::BusinessRejected, message);
}

core::ReplyResult FlowController::businessReply(const core::ReplyResult &check,
                                                core::FailureCategory category,
                                                const QString &message)
{
    core::ReplyResult base = check;
    base.kind = core::ReplyKind::BusinessError;
    return base.withCategory(category, message);
}

void FlowController::recordFailure(core::orderflow::FlowContext &context,
                                   core::FailureCategory category, const QString &detail)
{
    context.failureCategory = (category == core::FailureCategory::None)
                                  ? core::FailureCategory::Fatal
                                  : category;
    context.failureDetail = detail;
}

// 状态机把「事件没对应转移」和「边上的动作失败」都表达成返回值，但调用点原先
// 全部丢弃它，于是被拒绝的事件只剩 core 里一条 qWarning。这里统一消费：
// - Accepted：正常推进，不记日志；
// - None 事件：本步不推进状态，dispatch 必然 Rejected，属正常，不记日志；
// - Rejected：当前状态没有这条边。典型来源是迟到的回调（上一轮流程已结束）或界面
//   重复触发，记一条日志便于和「请求真的失败」区分；
// - ActionFailedTerminated：动作返回 false，状态机已按失败边收尾，终态钩子已跑；
// - ActionFailedNoTerminalEdge：动作返回 false，但该状态没有失败边，状态未动、
//   终态钩子没跑，这里要显式提示“流程没被收尾”，让调用方/用户看到差异。
void FlowController::reportDispatchResult(const QString &domain, int event, bool isNone,
                                         core::orderflow::DispatchResult result)
{
    if (result == core::orderflow::DispatchResult::Accepted || isNone) {
        return;
    }
    if (result == core::orderflow::DispatchResult::Rejected) {
        logMessage(_("%1流程忽略了事件 %2：当前状态没有对应转移").arg(domain).arg(event));
        return;
    }
    if (result == core::orderflow::DispatchResult::ActionFailedTerminated) {
        logMessage(_("%1流程的事件 %2 执行动作失败，流程已按失败收尾").arg(domain).arg(event));
    } else {
        logMessage(_("%1流程的事件 %2 执行动作失败，当前状态没有失败出口，流程状态未变")
                             .arg(domain).arg(event));
    }
}
