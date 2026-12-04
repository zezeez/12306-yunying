#include "core/protocol/ntp_protocol.h"

namespace core::protocol {

namespace {

// 1900-01-01 与 1970-01-01 之间的秒数。
constexpr std::int64_t kNtpEpochOffsetSeconds = 2208988800LL;

// NTP 时间戳的分数部分：低 32 位表示一秒的 2^32 分之一。
constexpr std::int64_t kFractionScale = 4294967296LL;

// 大端序读 64 位（RFC 5905 的时间戳字段是大端）。
std::uint64_t readBe64(const char *p)
{
    const auto *u = reinterpret_cast<const unsigned char *>(p);
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | static_cast<std::uint64_t>(u[i]);
    }
    return value;
}

// 大端序写 64 位。
void writeBe64(char *p, std::uint64_t value)
{
    auto *u = reinterpret_cast<unsigned char *>(p);
    for (int i = 0; i < 8; ++i) {
        u[i] = static_cast<unsigned char>((value >> (56 - 8 * i)) & 0xFF);
    }
}

} // namespace

std::int64_t ntpToUnixMs(std::int64_t ntpTimestamp)
{
    const std::uint64_t raw = static_cast<std::uint64_t>(ntpTimestamp);
    const std::uint64_t seconds = raw >> 32;
    const std::uint64_t fraction = raw & 0xFFFFFFFFULL;
    const std::int64_t unixSeconds = static_cast<std::int64_t>(seconds)
                                     - kNtpEpochOffsetSeconds;
    // 分数秒换毫秒：向下取整，误差不到 1 毫秒。
    const std::int64_t millis = static_cast<std::int64_t>((fraction * 1000ULL) / kFractionScale);
    return unixSeconds * 1000 + millis;
}

std::int64_t unixMsToNtpTimestamp(std::int64_t unixMs)
{
    const std::int64_t unixSeconds = unixMs / 1000;
    const std::int64_t millis = unixMs % 1000;
    const std::uint64_t seconds = static_cast<std::uint64_t>(unixSeconds + kNtpEpochOffsetSeconds);
    const std::uint64_t fraction = static_cast<std::uint64_t>(
        (static_cast<std::uint64_t>(millis < 0 ? millis + 1000 : millis) * kFractionScale) / 1000ULL);
    return static_cast<std::int64_t>((seconds << 32) | fraction);
}

QByteArray buildNtpRequest(std::int64_t transmitNtp)
{
    QByteArray packet(kNtpHeaderSize, '\0');
    char *data = packet.data();

    // LI(2)=0，VN(3)=4，Mode(3)=3（客户端）。
    data[0] = static_cast<char>((4 << 3) | 3);
    // stratum：客户端固定 0（表示"我未同步"）。
    data[1] = 0;
    // poll：6 秒。
    data[2] = 6;
    // precision：-16。
    data[3] = static_cast<char>(-16);
    // root delay / root dispersion / reference id / reference timestamp 保持 0。
    // origin 与 receive 在请求里也是 0；服务端会把我们的 transmit 回填到 origin。
    writeBe64(data + 40, static_cast<std::uint64_t>(transmitNtp));
    return packet;
}

NtpReplyDecision evaluateNtpReply(const QByteArray &packet,
                                   std::int64_t expectedOrigin,
                                   std::int64_t localReceiveMs)
{
    NtpReplyDecision decision;
    if (packet.size() < kNtpHeaderSize) {
        decision.verdict = NtpReplyVerdict::TooShort;
        return decision;
    }

    const char *data = packet.constData();
    const unsigned char first = static_cast<unsigned char>(data[0]);
    const int leapIndicator = (first >> 6) & 0x03;
    const int version = (first >> 3) & 0x07;
    const int mode = first & 0x07;
    const int stratum = static_cast<unsigned char>(data[1]);

    if (mode != 4) {
        decision.verdict = NtpReplyVerdict::NotServerMode;
        return decision;
    }
    if (version != 4) {
        decision.verdict = NtpReplyVerdict::UnsupportedVersion;
        return decision;
    }
    if (leapIndicator == 3) {
        // leap indicator 3 = 未同步。
        decision.verdict = NtpReplyVerdict::Unsynced;
        return decision;
    }
    if (stratum == 0) {
        // Kiss-o'-Death：服务器明确拒绝服务（RFC 5905 7.4）。
        decision.verdict = NtpReplyVerdict::KissOfDeath;
        return decision;
    }
    if (stratum > 15) {
        // stratum > 15 = 未同步（16 是保留值）。
        decision.verdict = NtpReplyVerdict::Unsynced;
        return decision;
    }

    const std::int64_t originNtp = static_cast<std::int64_t>(readBe64(data + 24));
    const std::int64_t receiveNtp = static_cast<std::int64_t>(readBe64(data + 32));
    const std::int64_t transmitNtp = static_cast<std::int64_t>(readBe64(data + 40));

    decision.originNtp = originNtp;
    if (originNtp != expectedOrigin) {
        // 这不是给我们那次请求的应答：伪造、重放，或上一轮的残留。
        decision.verdict = NtpReplyVerdict::OriginMismatch;
        return decision;
    }
    if (transmitNtp == 0) {
        decision.verdict = NtpReplyVerdict::ZeroTransmit;
        return decision;
    }

    // 标准四时间戳公式（RFC 5905 8）：
    //   t1 客户端发出，t2 服务器收到，t3 服务器发出，t4 客户端收到
    //   offset = ((t2 - t1) + (t3 - t4)) / 2
    const std::int64_t t1 = ntpToUnixMs(originNtp);
    const std::int64_t t2 = ntpToUnixMs(receiveNtp);
    const std::int64_t t3 = ntpToUnixMs(transmitNtp);
    const std::int64_t t4 = localReceiveMs;

    decision.roundTripMs = (t4 - t1) - (t3 - t2);
    if (decision.roundTripMs < 0) {
        decision.roundTripMs = 0;
    }
    const std::int64_t offsetMs = ((t2 - t1) + (t3 - t4)) / 2;
    decision.serverTimeMs = t4 + offsetMs;
    decision.verdict = NtpReplyVerdict::Accept;
    return decision;
}

} // namespace core::protocol
