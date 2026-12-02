#ifndef CORE_ORDERFLOW_FLOW_CONTEXT_H
#define CORE_ORDERFLOW_FLOW_CONTEXT_H

#include "core/data/configdata.h"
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

    void clear()
    {
        values.clear();
        config.reset();
        submitCommand.reset();
    }
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_CONTEXT_H
