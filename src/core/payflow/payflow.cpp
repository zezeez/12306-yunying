#include "core/payflow/payflow.h"

#include <initializer_list>

namespace core::payflow {

PayReplyVerdict judgeNoCompleteOrderReply(bool replyOk, bool hasOrder)
{
    if (!replyOk) {
        return PayReplyVerdict::Failed;
    }
    return hasOrder ? PayReplyVerdict::Proceed : PayReplyVerdict::NoPending;
}

PayReplyVerdict judgePayNoCompleteOrderReply(bool replyOk, bool status, bool hasExistError)
{
    if (!replyOk || !status || hasExistError) {
        return PayReplyVerdict::Failed;
    }
    return PayReplyVerdict::Proceed;
}

PayReplyVerdict judgeCandidateQueueReply(bool replyOk, bool hasFlag, int status,
                                         bool hasReserveNo)
{
    if (!replyOk) {
        return PayReplyVerdict::Failed;
    }
    if (!hasFlag || status != 1 || !hasReserveNo) {
        return PayReplyVerdict::NoPending;
    }
    return PayReplyVerdict::Proceed;
}

PayReplyVerdict judgeCandidatePayReply(bool replyOk, bool status, bool flag)
{
    if (!replyOk || !status || !flag) {
        return PayReplyVerdict::Failed;
    }
    return PayReplyVerdict::Proceed;
}

PayPageVerdict judgePayWebBusinessReply(const core::ReplyResult &replyCheck,
                                        bool isHtmlPage, bool bodyEmpty)
{
    // 传输失败（超时/断连/拒绝）必须走失败终态并保留底层错误；
    // 旧实现把 !replyOk 一律归到 NoPage，用户看到的是"没有收银台"而不是网络故障。
    if (replyCheck.kind == core::ReplyKind::TransportError) {
        return PayPageVerdict::TransportFailed;
    }
    // HTTP/JSON 回包说明这一轮没有收银台，不是业务失败。
    if (!replyCheck.isOk() || !isHtmlPage) {
        return PayPageVerdict::NoPage;
    }
    return bodyEmpty ? PayPageVerdict::Failed : PayPageVerdict::PageReady;
}

namespace {

core::orderflow::FlowPolicy<PayFlowState, PayFlowEvent> payPolicy()
{
    core::orderflow::FlowPolicy<PayFlowState, PayFlowEvent> policy;
    policy.domain = QStringLiteral("payment");
    policy.idleState = PayIdle;
    policy.succeededState = PaySucceeded;
    policy.failedState = PayFailed;
    policy.cancelledState = PayCancelled;
    policy.noneEvent = PayFlowEvent::None;
    policy.failedEvent = PayFlowEvent::Failed;
    policy.beginEvent = PayFlowEvent::BeginOrder;
    // 支付没有「原地重试」的边：单步重发可能重复唤起网关，失败就是终态。
    policy.retryEvent = PayFlowEvent::None;
    policy.entryEvents = {PayFlowEvent::BeginOrder, PayFlowEvent::BeginCandidate,
                          PayFlowEvent::BeginOrderDirect, PayFlowEvent::BeginCandidateDirect};
    return policy;
}

} // namespace

PayFlow::PayFlow()
    : FlowMachine<PayFlowState, PayFlowEvent, PayContext>(payPolicy())
{
    const PayFlowState states[] = {
        PayIdle, PayQueryingOrder, PayStartingOrder, PayInitializingOrder,
        PayCheckingOrder, PayQueryingCandidate, PayStartingCandidate,
        PayInitializingCandidate, PayCheckingCandidate, PayWaitingIp,
        PayOpeningPage, PaySucceeded, PayFailed, PayCancelled
    };

    // 公网 IP 是与 payForm 并行的请求，可能在任何一步落地。除了 PayWaitingIp
    // 之外它都不改变状态，只更新上下文；迟到的回包不该把流程推回起点。
    for (PayFlowState state : states) {
        addTransition(state, PayFlowEvent::IpReady, state);
        if (state != PaySucceeded) {
            addTransition(state, PayFlowEvent::Failed, PayFailed);
        }
        if (state != PayIdle && state != PaySucceeded && state != PayFailed &&
            state != PayCancelled) {
            addTransition(state, PayFlowEvent::Cancelled, PayCancelled);
        }
    }

    // 终态可以开新一轮：令牌由订单流每次注入，上一轮的暂存必须在入口清掉。
    for (PayFlowState terminal : {PaySucceeded, PayFailed, PayCancelled}) {
        addTransition(terminal, PayFlowEvent::BeginOrder, PayQueryingOrder);
        addTransition(terminal, PayFlowEvent::BeginCandidate, PayQueryingCandidate);
        addTransition(terminal, PayFlowEvent::BeginOrderDirect, PayCheckingOrder);
        addTransition(terminal, PayFlowEvent::BeginCandidateDirect, PayInitializingCandidate);
    }
    // Idle 同样接受四种入口（直接唤起发生在订单成功之后，此时支付机是 Idle）。
    addTransition(PayIdle, PayFlowEvent::BeginOrder, PayQueryingOrder);
    addTransition(PayIdle, PayFlowEvent::BeginCandidate, PayQueryingCandidate);
    addTransition(PayIdle, PayFlowEvent::BeginOrderDirect, PayCheckingOrder);
    addTransition(PayIdle, PayFlowEvent::BeginCandidateDirect, PayInitializingCandidate);

    // 普通订单：查询待支付单 → 发起支付 → 初始化 → 取 payForm → 等 IP → 收银台。
    addTransition(PayQueryingOrder, PayFlowEvent::Succeeded, PayStartingOrder);
    addTransition(PayQueryingOrder, PayFlowEvent::NoPendingOrder, PayIdle);
    addTransition(PayStartingOrder, PayFlowEvent::Succeeded, PayInitializingOrder);
    addTransition(PayInitializingOrder, PayFlowEvent::Succeeded, PayCheckingOrder);

    // 候补：队列查询 → 候补支付 → 初始化 → 检查 → 同一个 PayWaitingIp。
    addTransition(PayQueryingCandidate, PayFlowEvent::Succeeded, PayStartingCandidate);
    addTransition(PayQueryingCandidate, PayFlowEvent::NoPendingOrder, PayIdle);
    addTransition(PayStartingCandidate, PayFlowEvent::Succeeded, PayInitializingCandidate);
    addTransition(PayInitializingCandidate, PayFlowEvent::Succeeded, PayCheckingCandidate);

    // 两条分支都在这里合流：payForm 到了但 IP 可能还在路上。
    addTransition(PayCheckingOrder, PayFlowEvent::Succeeded, PayWaitingIp);
    addTransition(PayCheckingCandidate, PayFlowEvent::Succeeded, PayWaitingIp);
    addTransition(PayWaitingIp, PayFlowEvent::IpReady, PayOpeningPage);
    addTransition(PayOpeningPage, PayFlowEvent::Succeeded, PaySucceeded);
    addTransition(PayOpeningPage, PayFlowEvent::NoPage, PayIdle);
}

} // namespace core::payflow
