#ifndef NET_ORDERFLOW_FLOWCONTROLLER_H
#define NET_ORDERFLOW_FLOWCONTROLLER_H

#include "core/config/appconfig.h"
#include "core/orderflow/flow_context.h"
#include "core/orderflow/flow_strategy.h"
#include "core/protocol/http_reply.h"
#include "net/common/protocolclient.h"

#include <QObject>

#include <functional>

class SessionData;
class ILoginService;
class IQueryService;
class IPayService;
namespace net { class QueryProtocolState; }

// 订单流程与候补流程共用的底座。
//
// 它只提供两样东西：协议三件套（传输/日志/指标，已在 ProtocolClient 里）与
// 兄弟域依赖（会话、跨域协议状态、登录/查票/支付）。两条流程各自的状态机、
// 策略、上下文、轮次暂存与请求回包都不在这里——它们在各自的控制器里，
// 因此订单轮次与候补轮次可以各自独立测试、独立推理。
class FlowController : public QObject, public net::ProtocolClient
{
    Q_OBJECT
public:
    FlowController(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                   SessionData &session, net::QueryProtocolState &state,
                   ILoginService &login, IQueryService &query, IPayService &pay);
    ~FlowController() override;

protected:
    // 本流程的配置快照：流程开始时冻结一份，之后每一步都读它。
    // 调用方必须传自己的上下文——不再有「候补在跑就自动读候补快照」这种
    // 由另一个流程的活跃状态决定读哪份配置的写法。
    AppConfig::ConfigSnapshot configFor(const core::orderflow::FlowContext &context) const;

    // 两条流程共用的失败分流：日志、类别判定、重试预算与排期全在这里，
    // 策略对象与上下文由调用方按流程注入。能否重试由状态机的 Retry 出边决定，
    // 调用点不再传「本步骤处于哪个状态」这种硬编码参数。
    enum class CheckDecision { Proceed, Defer, Fail };
    CheckDecision classifyCheckFailure(core::orderflow::FlowStrategy &strategy,
                                       core::orderflow::FlowContext &context,
                                       const core::ReplyResult &check,
                                       const char *stageKey, bool retryable,
                                       const QString &stageName,
                                       std::function<void()> retryAction);

    // 业务层的 status=false 也要带类别：登录失效、系统忙、明确业务拒绝不能混在一起。
    // 只依据服务端返回的短消息判定，不把消息原文写进分类结果以外的日志。
    static core::ReplyResult classifyBusinessReply(const core::ReplyResult &check,
                                                    const QString &message);
    // 已确认的业务失败：明确指定类别，避免走默认 BusinessRejected 判断遗漏。
    static core::ReplyResult businessReply(const core::ReplyResult &check,
                                            core::FailureCategory category,
                                            const QString &message);

    // 记录本轮失败的事实：类别 + 给用户看的短说明。
    //
    // 失败事实只有终态钩子这一个出口，解析函数只返回事件；这条记录就是两者
    // 之间唯一的通道。类别缺省时按 Fatal 处理：说不清原因时，宁可让界面知道
    // 「这一轮彻底结束了」，也不要让它以为还能重试。
    static void recordFailure(core::orderflow::FlowContext &context,
                              core::FailureCategory category, const QString &detail);

    // 状态推进的唯一出口：dispatch 的返回值在这里被消费（见 reportDispatchResult），
    // 调用方不需要（也不应该）再各自判断 DispatchResult。
    void reportDispatchResult(const QString &domain, int event, bool isNone,
                              core::orderflow::DispatchResult result);

    SessionData &sessionData;
    net::QueryProtocolState &m_state;
    ILoginService &m_login;
    IQueryService &m_query;
    IPayService &m_pay;
};

#endif // NET_ORDERFLOW_FLOWCONTROLLER_H
