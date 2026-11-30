#ifndef CORE_ORDERFLOW_FLOW_CONTEXT_H
#define CORE_ORDERFLOW_FLOW_CONTEXT_H

#include <QString>
#include <QVariantMap>

namespace app {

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
    }
};

} // namespace app

#endif // CORE_ORDERFLOW_FLOW_CONTEXT_H
