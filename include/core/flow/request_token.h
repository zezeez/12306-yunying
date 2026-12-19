#ifndef CORE_FLOW_REQUEST_TOKEN_H
#define CORE_FLOW_REQUEST_TOKEN_H

#include <atomic>
#include <cstdint>

namespace core::flow {

// 统一代次：发起时取 token()，回包入口用 isCurrent(token) 判活，
// 取消/重开用 invalidate() 作废全部在途回包。三件套只有这一个实现，
// 网络域不再各自手写 quint64 serial / generation。
//
// 用原子是为了让「界面线程取消 + 网络线程回包」的竞态有确定的先后：
// 取号与作废都带 acquire/release 语义，迟到回包不会被误判成本轮。
class RoundToken
{
public:
    std::uint64_t value() const { return m_value.load(std::memory_order_acquire); }
    // 新一轮开始：返回新 token，旧 token 全部过期。
    std::uint64_t begin()
    {
        return m_value.fetch_add(1, std::memory_order_acq_rel) + 1;
    }
    // 取消/注销：同样作废旧 token，但不改变「是否开过轮」的语义。
    void invalidate() { begin(); }
    bool isCurrent(std::uint64_t token) const
    {
        return token == value();
    }
    bool isStale(std::uint64_t token) const { return !isCurrent(token); }
    // 冻结另一个 token 的当前值（如取码退避定时器冻结登录轮次），不推进代次。
    void set(std::uint64_t token) { m_value.store(token, std::memory_order_release); }

private:
    std::atomic<std::uint64_t> m_value{0};
};

// Epoch 是与 RoundToken 同语义的命名别名：会话/升级轮次用 Epoch 表达
// 「整个上下文换了一代」，请求级代次用 RoundToken 表达「这一轮请求」。
using Epoch = RoundToken;

// 单飞名额：同一时刻只允许一个发起方持有。claim 失败时整轮不得发生，
// release 必须在所有成功/失败/取消路径上恰好调用一次。
class SingleFlight
{
public:
    bool tryClaim()
    {
        return !m_held.exchange(true, std::memory_order_acq_rel);
    }
    void release() { m_held.store(false, std::memory_order_release); }
    bool claimed() const { return m_held.load(std::memory_order_acquire); }

    // RAII：作用域退出自动释放，避免异常/早退路径漏 release。
    class Guard
    {
    public:
        explicit Guard(SingleFlight &flight) : m_flight(flight) {}
        ~Guard() { m_flight.release(); }
        Guard(const Guard &) = delete;
        Guard &operator=(const Guard &) = delete;

    private:
        SingleFlight &m_flight;
    };

private:
    std::atomic<bool> m_held{false};
};

} // namespace core::flow

#endif // CORE_FLOW_REQUEST_TOKEN_H
