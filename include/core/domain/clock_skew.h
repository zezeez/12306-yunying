#ifndef CORE_DOMAIN_CLOCK_SKEW_H
#define CORE_DOMAIN_CLOCK_SKEW_H

#include <cstdint>

// 系统时钟的偏差策略。
//
// 为什么要有一份显式策略：NTP 应答本身没有认证（没有密钥，digest 是空密钥算的，
// 任何人都能伪造），而"把系统时钟往前拨"能让过期的证书重新有效、"往回拨"能让
// 已失效的凭据复活。旧实现只判断"偏差 > 10 毫秒就改时钟"——那等于把系统时钟
// 的写权限交给了任何一个能伪造 UDP 应答的人。
//
// 现在改钟要走一条受审计的路径：
//   * 偏差在噪声范围内（默认 500 毫秒）不动时钟——旧实现的 10 毫秒阈值会让每次
//     同步都重写一次时钟；
//   * 向前偏差超过上限（默认 24 小时）判定为应答不可信，拒绝；
//   * 向后偏差超过上限（自动模式 5 分钟、手动模式 1 小时）同样拒绝：
//     回拨时钟是最危险的一种偏差。
//
// 手动模式（用户明确点了"立即同步时间"）给回拨留更大的窗口：这时发起请求的是
// 用户本人，被伪造的应答要恰好撞上用户点按钮的那一刻。即便如此，窗口也是封顶的
// ——更大的偏差只能由操作系统自己的设置来纠正，不靠一条没认证的 UDP 应答。
namespace core {

// 同步场景：自动（开机/定时触发）还是手动（用户明确要求）。
enum class ClockSyncMode
{
    Automatic,
    Manual,
};

// 策略结论。
enum class ClockSkewVerdict
{
    Accept,  // 可以改钟
    Ignore,  // 偏差在噪声范围内，不改
    Refuse,  // 偏差超出可信范围，拒绝改
};

// 拒绝/忽略的原因（core 只给结论，措辞由 app 层翻译）。
enum class ClockSkewReason
{
    None,
    WithinNoise,      // 偏差太小
    ForwardTooLarge,  // 服务端比本机快得离谱
    BackwardTooLarge, // 服务端比本机慢得离谱（回拨）
};

struct ClockSkewDecision
{
    ClockSkewVerdict verdict = ClockSkewVerdict::Ignore;
    ClockSkewReason reason = ClockSkewReason::None;
    std::int64_t deltaMs = 0;  // 服务端时间 - 本机时间
};

// 策略参数。默认值写在头里，调用方按需覆盖。
struct ClockSkewPolicy
{
    // 小于这个偏差视为噪声，不动时钟。
    std::int64_t ignoreThresholdMs = 500;
    // 服务端最多可以比本机快多少。
    std::int64_t maxForwardSkewMs = 24LL * 60 * 60 * 1000;
    // 自动模式下服务端最多可以比本机慢多少（防回拨）。
    std::int64_t maxBackwardSkewMs = 5LL * 60 * 1000;
    // 手动模式下服务端最多可以比本机慢多少（用户明确要求，放宽但封顶）。
    std::int64_t manualMaxBackwardSkewMs = 60LL * 60 * 1000;
};

// 判定一次时钟偏差能不能落地。
//
// localMs / serverMs 都是 Unix 毫秒。纯函数：不读时钟、不写时钟，
// 便于在 core 内直接测。
inline ClockSkewDecision evaluateClockSkew(std::int64_t localMs, std::int64_t serverMs,
                                            ClockSyncMode mode,
                                            const ClockSkewPolicy &policy = ClockSkewPolicy())
{
    ClockSkewDecision decision;
    decision.deltaMs = serverMs - localMs;

    const std::int64_t abs = decision.deltaMs < 0 ? -decision.deltaMs : decision.deltaMs;
    if (abs <= policy.ignoreThresholdMs) {
        decision.verdict = ClockSkewVerdict::Ignore;
        decision.reason = ClockSkewReason::WithinNoise;
        return decision;
    }
    if (decision.deltaMs > 0) {
        if (decision.deltaMs > policy.maxForwardSkewMs) {
            decision.verdict = ClockSkewVerdict::Refuse;
            decision.reason = ClockSkewReason::ForwardTooLarge;
            return decision;
        }
    } else {
        const std::int64_t limit = (mode == ClockSyncMode::Manual) ? policy.manualMaxBackwardSkewMs
                                                                  : policy.maxBackwardSkewMs;
        if (-decision.deltaMs > limit) {
            decision.verdict = ClockSkewVerdict::Refuse;
            decision.reason = ClockSkewReason::BackwardTooLarge;
            return decision;
        }
    }
    decision.verdict = ClockSkewVerdict::Accept;
    decision.reason = ClockSkewReason::None;
    return decision;
}

} // namespace core

#endif // CORE_DOMAIN_CLOCK_SKEW_H
