#ifndef CORE_PROTOCOL_NTP_PROTOCOL_H
#define CORE_PROTOCOL_NTP_PROTOCOL_H

#include <QByteArray>

#include <cstdint>

// NTP（RFC 5905）报文构造与应答校验。
//
// 为什么协议判定要放在 core：lib/ntp 只是收发 UDP 的壳，真正决定"这个应答
// 能不能信"的逻辑必须能被单测覆盖——测试套件链接的是 corelib，不会链接
// lib/ntp。放在这里，这几条判定就有确定的回归保护。
//
// 旧实现的问题（审查报告 Medium 第 7 条）：
//   * 收到任何 UDP 应答，只要 stratum != 0 就拿来算时间；
//   * 从不校验 mode/version/stratum 上界/leap indicator；
//   * 从不校验应答里的 origin 是否就是我们发出的那次请求；
//   * digest 用空密钥算，等于没有认证；
//   * 偏差超过 10 毫秒就把系统时钟往前拨——往回拨能让过期证书重新有效。
//
// 现在的边界：
//   * 应答必须结构合法：mode=4（服务器）、version=4、stratum 在 1..15、
//     leap indicator != 3（未同步）；
//   * 应答的 origin 必须逐位等于我们发出的发送时刻——这不是密码学认证
//     （公共 NTP 服务器没有共享密钥），但它挡住了"不是给我们这次请求的应答"
//     这类伪造与重放；
//   * 时间估计用标准的四时间戳公式，并只作为"偏差"交给上层策略判断。
namespace core::protocol {

// NTP 报文头长度（不含可选的 keyid/digest）。
constexpr int kNtpHeaderSize = 48;

// NTP 时间戳：自 1900-01-01 起的秒数占高 32 位，小数秒占低 32 位。
// 与 Unix 毫秒互转。
std::int64_t ntpToUnixMs(std::int64_t ntpTimestamp);
std::int64_t unixMsToNtpTimestamp(std::int64_t unixMs);

// 应答的判定结论。
enum class NtpReplyVerdict
{
    Accept,            // 结构合法且 origin 对得上，可以用
    TooShort,          // 长度不足一个完整报文头
    NotServerMode,     // mode 不是 4：不是服务器应答
    UnsupportedVersion,// version 不是 4
    KissOfDeath,       // stratum == 0：服务器明确拒绝服务（RFC 5905 7.4）
    Unsynced,          // leap indicator == 3 或 stratum > 15：服务器时钟没同步
    OriginMismatch,    // 回填的 origin 与我们发出的发送时刻不符：不是给我们的应答
    ZeroTransmit,      // 服务端发送时刻为 0：拿不到可信时间
};

struct NtpReplyDecision
{
    NtpReplyVerdict verdict = NtpReplyVerdict::TooShort;
    // 估计的服务端时间（Unix 毫秒）。仅 verdict == Accept 时有意义。
    std::int64_t serverTimeMs = 0;
    // 估计的往返时延（毫秒）。
    std::int64_t roundTripMs = 0;
    // 服务端回填的客户端发送时刻（NTP 单位）。
    std::int64_t originNtp = 0;
};

// 解析并校验一次 NTP 应答。
//
// packet         收到的原始字节
// expectedOrigin 我们发出请求时写入的发送时刻（NTP 单位）——服务端应原样回填
// localReceiveMs 收到应答时的本机时间（Unix 毫秒）
NtpReplyDecision evaluateNtpReply(const QByteArray &packet,
                                   std::int64_t expectedOrigin,
                                   std::int64_t localReceiveMs);

// 构造客户端请求：48 字节，version 4 / mode 3，无认证（不填 digest）。
QByteArray buildNtpRequest(std::int64_t transmitNtp);

} // namespace core::protocol

#endif // CORE_PROTOCOL_NTP_PROTOCOL_H
