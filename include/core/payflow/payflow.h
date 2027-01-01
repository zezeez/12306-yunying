#ifndef CORE_PAYFLOW_PAYFLOW_H
#define CORE_PAYFLOW_PAYFLOW_H

#include "core/orderflow/flow_context.h"
#include "core/orderflow/flow_machine.h"
#include "core/protocol/http_reply.h"

#include <QMetaType>
#include <QUrl>
#include <QVariantMap>

namespace core::payflow {

// 支付流程的状态。普通订单与候补各有前半段，收到 payForm 后合流到同一段
// 「等公网 IP → 打开支付页」。合并的是后半段，不是把两条流程揉成一张大表。
enum PayFlowState {
    PayIdle,
    PayQueryingOrder,
    PayStartingOrder,
    PayInitializingOrder,
    PayCheckingOrder,
    PayQueryingCandidate,
    PayStartingCandidate,
    PayInitializingCandidate,
    PayCheckingCandidate,
    PayWaitingIp,
    PayOpeningPage,
    PaySucceeded,
    PayFailed,
    PayCancelled
};

// 状态机只接收「这一步发生了什么」，不接收「下一步去哪个状态」。
// 公网 IP 与 payForm 是并行的两个回包，谁先到都靠 IpReady / Succeeded
// 这两条边落到同一个 PayWaitingIp，不再让 payWebBusiness 赌 publicIp 已经填好。
enum class PayFlowEvent {
    None,
    BeginOrder,           // 菜单：查询未完成订单
    BeginCandidate,       // 菜单：查询待支付候补订单
    BeginOrderDirect,     // 订单成功后直接唤起支付（跳过查询/下单）
    BeginCandidateDirect, // 候补成功后直接唤起支付（跳过查询）
    Succeeded,            // 当前步骤成功
    IpReady,              // 公网 IP 已取值（成功或明确不可用都算就绪）
    RetryCheckNew,        // 只读的 checkNew 尚未拿到 payForm，稍后重查（有界）
    NoPendingOrder,       // 服务端没有待支付订单
    NoPage,               // 收银台没有产出可打开的页面
    Failed,
    Cancelled
};

// 一轮支付里在状态之间流转的数据。与订单/候补流程的 Context 一样，
// 跨状态数据只放在这里，PayClient 不再持有可变的 payForm/publicIp 成员。
class PayContext : public core::orderflow::FlowContext
{
public:
    QString sequenceNo;
    QString arriveTime;
    QString reserveNo;
    QString publicIp;
    QVariantMap payForm;
    QUrl pageUrl;
    // IP 阶段是否已结束（成功取到值或明确不可用都置 true）。
    // 只判 publicIp 非空会把「IP 失败回包先到」误当成「IP 还没好」：那个
    // IpReady 被其他状态的自环吞掉后，payForm 到达进入 PayWaitingIp 就再无人
    // 补发事件，流程永久卡死。改用本锁存事实，迟到/早到的 IP 回包都能收敛。
    bool ipCompleted = false;
    // payCheckNew 回包 payForm 为空的有界重试次数（订单落定可能有短暂延迟）。
    int payFormEmptyRetries = 0;

    bool hasPublicIp() const { return !publicIp.isEmpty(); }

    void clear() override
    {
        core::orderflow::FlowContext::clear();
        sequenceNo.clear();
        arriveTime.clear();
        reserveNo.clear();
        publicIp.clear();
        payForm.clear();
        pageUrl = QUrl();
        ipCompleted = false;
        payFormEmptyRetries = 0;
    }
};

// 回包判定是纯函数：net 层把 QNetworkReply 解析成事实后交给它们，
// 判定本身能在不联网的单测里覆盖。返回值直接映射成 PayFlowEvent，
// 解析函数不再自己决定「下一步调哪个请求」。
enum class PayReplyVerdict {
    Proceed,   // Succeeded
    NoPending, // NoPendingOrder
    Failed     // Failed
};

PayReplyVerdict judgeNoCompleteOrderReply(bool replyOk, bool hasOrder);
PayReplyVerdict judgePayNoCompleteOrderReply(bool replyOk, bool status, bool hasExistError);
PayReplyVerdict judgeCandidateQueueReply(bool replyOk, bool hasFlag, int status,
                                         bool hasReserveNo);
PayReplyVerdict judgeCandidatePayReply(bool replyOk, bool status, bool flag);

// 公网 IP 预热缓存的有效期（毫秒）。登录成功后 STUN 取一次，之后每笔支付
// 在有效期内直接复用，避免同一 IP 被反复查询；过期后再取一次刷新。
constexpr qint64 kPublicIpCacheTtlMs = 30 * 60 * 1000; // 30 分钟

// 缓存是否可直接复用。纯函数：ip 非空、取到时间有效（>0 且不晚于 now）、
// 且未超过 ttlMs 才命中。now 由调用方传入（用单调/墙钟取决于调用点），
// 便于单测在无需真实等待的情况下覆盖命中/过期/时钟回拨边界。
inline bool publicIpCacheFresh(const QString &ip, qint64 fetchedAtMs,
                               qint64 nowMs, qint64 ttlMs = kPublicIpCacheTtlMs)
{
    return !ip.isEmpty() && fetchedAtMs > 0 && nowMs >= fetchedAtMs
           && (nowMs - fetchedAtMs) < ttlMs;
}

// 收银台回包的特殊之处：12306 把可用的支付页当作 text/html 返回，不走 JSON 解析。
// 判定只看传输是否成功、正文是否为非空 HTML；这个事实集中在一处。
enum class PayPageVerdict {
    PageReady,
    NoPage,
    TransportFailed, // 传输失败：收银台页面根本没到达，不等于"这轮没有收银台"
    Failed
};

PayPageVerdict judgePayWebBusinessReply(const core::ReplyResult &replyCheck,
                                         bool isHtmlPage, bool bodyEmpty);

// 支付状态机：转移表在构造期固定，运行期只允许给已有边挂动作。
// 动作只发本步请求并返回成功与否；下一步去哪由表决定。
class PayFlow : public core::orderflow::FlowMachine<PayFlowState, PayFlowEvent, PayContext>
{
public:
    PayFlow();

    bool canBeginOrder() const { return hasEdge(state(), PayFlowEvent::BeginOrder); }
    bool canBeginCandidate() const { return hasEdge(state(), PayFlowEvent::BeginCandidate); }
};

} // namespace core::payflow

// 支付状态要跨线程送给界面，需要能投递。
Q_DECLARE_METATYPE(core::payflow::PayFlowState)

#endif // CORE_PAYFLOW_PAYFLOW_H
