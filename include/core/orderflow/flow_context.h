#ifndef CORE_ORDERFLOW_FLOW_CONTEXT_H
#define CORE_ORDERFLOW_FLOW_CONTEXT_H

#include "core/config/configdata.h"
#include "core/domain/candidate_info.h"
#include "core/orderflow/submit_command.h"

#include <memory>

#include <QString>
#include <QVariantMap>

namespace core::orderflow {

// values 里用到的键。集中定义后，拼错键名会在编译期报错，
// 而不是运行时静默取到默认构造的 QVariant（比如空 reserve_no 请求）。
namespace flowkeys {

inline constexpr char kCandidateDate[] = "candidateDate";
inline constexpr char kReserveNo[] = "reserve_no";
// 每个步骤各自记瞬时失败次数；不同步骤互不占用预算。
inline constexpr char kRetryCheckUser[] = "retry.checkUser";
inline constexpr char kRetryInitDc[] = "retry.initDc";
inline constexpr char kRetryCheckOrder[] = "retry.checkOrder";
inline constexpr char kRetryQueueCount[] = "retry.queueCount";
inline constexpr char kRetryWaitOrder[] = "retry.waitOrder";
inline constexpr char kRetryOrderResult[] = "retry.orderResult";
inline constexpr char kRetryCheckFace[] = "retry.checkFace";
inline constexpr char kRetryCandidateInitPassengers[] = "retry.candidateInitPassengers";
inline constexpr char kRetryCandidateQueue[] = "retry.candidateQueue";

} // namespace flowkeys

// 状态之间共享的数据载体（基类）。
// 状态机只决定「下一步去哪个状态」，动作读写的数据都放在这里，不再散落在实现类的成员里：
//   values     各状态需要传递的中间数据（车次、席别、下单号、reserve_no 等）。
//
// 流程身份（会话号、令牌）不再挂在这里：会话号由登录域持有、令牌是服务端凭据
// （订单的 initDc 回包产物在 OrderContext::submitRuntime，候补的候补单号在
// CandidateContext::candidateInfo）。挂在这里既没人读，又会在 clear() 时
// 让人误以为「令牌能跨轮复用」。
//
// 基类只放两条流程真正共用的东西。订单专属的草稿与服务端凭据在 OrderContext，
// 候补专属的跨日期车次与候选席别在 CandidateContext：类型上就分开了，
// 订单动作拿不到候补的累积数据，反之亦然。
class FlowContext
{
public:
    FlowContext() = default;
    virtual ~FlowContext() = default;

    FlowContext(const FlowContext &) = delete;
    FlowContext &operator=(const FlowContext &) = delete;

    QVariantMap values;
    // 流程开始那一刻冻结的配置快照。同一轮流程内的所有步骤都读这一份，
    // 用户在流程中途改设置不会让「前半段按旧配置、后半段按新配置」。
    // 为空表示流程还没开始（或没有快照可用），此时才回落到实时配置。
    std::shared_ptr<const ConfigData> config;

    template <typename T>
    T value(const QString &key, const T &fallback = T()) const
    {
        const auto it = values.constFind(key);
        return it == values.constEnd() ? fallback : it->value<T>();
    }

    void setValue(const QString &key, const QVariant &value)
    {
        values.insert(key, value);
    }

    void removeValue(const QString &key)
    {
        values.remove(key);
    }

    // 一轮开始的整体替换：上一轮残留的 token / 草稿不能漏进新一轮。
    // 派生类负责把自己那份专属数据一起换掉。
    virtual void clear()
    {
        values.clear();
        config.reset();
    }
};

// 订单流程的上下文：本轮订单命令的只读快照与本轮的服务端凭据。
// 以前这些字段放在 SessionData::submitTicketInfo 里，被订单/候补/支付/查票
// 四个域同时读写；现在只在本流程内流转，跨域要 token 走显式传递。
class OrderContext : public FlowContext
{
public:
    // 本轮订单命令的只读快照。所有订单请求都经访问器读草稿/选座，
    // 不再读 SessionData 里那份可被后续查询回包覆盖的共享 SubmitTicketInfo。
    std::shared_ptr<const SubmitCommand> submitCommand;
    // 本轮订单的服务端凭据（initDc 回包产生）。
    SubmitRuntime submitRuntime;

    void clear() override
    {
        FlowContext::clear();
        submitCommand.reset();
        submitRuntime = SubmitRuntime();
    }
};

// 候补流程的上下文：本轮候补的累积数据（跨日期车次、提交串、旅客、候选席别）。
// 它是「一轮候补」的暂存，不再是跨流程共享的 SessionData 大对象。
class CandidateContext : public FlowContext
{
public:
    CandidateInfo candidateInfo;

    // clear() 故意不动 candidateInfo：候补的 diffDateTrain 是跨多次 candidateEntry
    // 累积的，candidateEntry() 恰是在 clear() 之后读它来决定 Begin 还是 Resume。
    // 真正结束一轮时由 clearCandidate() 显式丢弃。
    void clearCandidate()
    {
        candidateInfo = CandidateInfo();
    }
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_CONTEXT_H
