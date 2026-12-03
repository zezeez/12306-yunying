#ifndef CORE_ORDERFLOW_FLOW_CONTEXT_H
#define CORE_ORDERFLOW_FLOW_CONTEXT_H

#include "core/config/configdata.h"
#include "core/domain/data_types.h"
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
inline constexpr char kToken[] = "token";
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

// 状态之间共享的数据载体。
// 状态机只决定「下一步去哪个状态」，动作读写的数据都放在这里，不再散落在实现类的成员里：
//   sessionId  一个登录会话对应一条流程，可用来给多条流程建索引；
//   token      本次流程的令牌（提交令牌、候补单号等），用于区分同一会话里的多次尝试；
//   values     各状态需要传递的中间数据（车次、席别、下单号、reserve_no 等）。
struct FlowContext {
    QString sessionId;
    QString token;
    QVariantMap values;
    // 流程开始那一刻冻结的配置快照。同一轮流程内的所有步骤都读这一份，
    // 用户在流程中途改设置不会让「前半段按旧配置、后半段按新配置」。
    // 为空表示流程还没开始（或没有快照可用），此时才回落到实时配置。
    std::shared_ptr<const ConfigData> config;
    // 本轮订单流程的提交草稿快照：查询结果到达时冻结一次，之后所有订单请求只读它。
    // 查询结果再回来只会生成新命令，不能改这一份，更不能覆盖 SessionData 里的共享草稿。
    // 为空表示没有订单在跑（例如只有候补流程），订单请求侧会读到空的默认草稿。
    std::shared_ptr<const SubmitCommand> submitCommand;
    // 本轮订单的服务端凭据（initDc 回包产生）与本轮候补的累积数据（跨日期车次、
    // 提交串、旅客、候选席别）。它们都是"一轮流程"的暂存，不再是跨流程共享的
    // SessionData 大对象；Begin 时 clear() 整体换一份，其它域看不到中间态。
    SubmitRuntime submitRuntime;
    CandidateInfo candidateInfo;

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

    // 订单 Begin 时整轮替换：上一轮残留的 token / 草稿不能漏进新一轮。
    // 注意不清 candidateInfo：候补的 diffDateTrain 是跨多次 candidateEntry 累积的，
    // candidateEntry() 恰是在 clear() 之后读它来决定 Begin 还是 Resume。
    void clear()
    {
        values.clear();
        config.reset();
        submitCommand.reset();
        submitRuntime = SubmitRuntime();
    }

    // 候补进入终态时显式丢弃整轮累积数据；与 clear() 分开，避免误伤 Resume 路径。
    void clearCandidate()
    {
        candidateInfo = CandidateInfo();
    }
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_CONTEXT_H
