#include <QtTest>

#include "core/domain/clock_skew.h"
#include "core/protocol/ntp_protocol.h"

#include <cstdlib>

// 时钟同步的两道闸门：
//   * core::evaluateClockSkew —— 偏差能不能落地（纯策略）；
//   * core::protocol::evaluateNtpReply —— 这个应答是不是给我们的、结构合不合法。
//
// 背景（审查报告 Medium 第 7 条）：旧的 NTP 实现只判断"收到 48 字节、stratum != 0"，
// 然后偏差超过 10 毫秒就把系统时钟往前拨。任何能往客户端发 UDP 包的人都能改系统时钟，
// 往回拨就能让过期证书重新有效。这里把两条判定都钉死成可回归的断言。
class ClockTest : public QObject
{
    Q_OBJECT

private slots:
    // 偏差策略
    void skewWithinNoiseIsIgnored();
    void skewForwardWithinLimitIsAccepted();
    void skewForwardOverLimitIsRefused();
    void skewBackwardOverAutomaticLimitIsRefused();
    void skewBackwardWithinAutomaticLimitIsRefusedButManualAccepts();
    void skewBackwardOverManualLimitIsRefusedInBothModes();
    void skewBoundariesAreExact();

    // NTP 应答校验
    void replyShorterThanHeaderIsRejected();
    void replyFromClientModeIsRejected();
    void replyWithWrongVersionIsRejected();
    void replyWithLeapIndicatorThreeIsRejected();
    void replyWithZeroStratumIsRejected();
    void replyWithStratumAboveFifteenIsRejected();
    void replyWithForeignOriginIsRejected();
    void replyWithZeroTransmitIsRejected();
    void validReplyYieldsServerTimeAndRoundTrip();

    // 请求构造与时间戳换算
    void requestHasClientLayout();
    void ntpTimestampRoundTripKeepsMilliseconds();
};

namespace {

constexpr std::int64_t kMinute = std::int64_t(60) * 1000;
constexpr std::int64_t kHour = 60 * kMinute;

// 造一个 NTP 应答报文（48 字节头）。
QByteArray makeReply(int leapIndicator, int version, int mode, int stratum,
                     std::int64_t originNtp, std::int64_t receiveNtp, std::int64_t transmitNtp)
{
    QByteArray packet(core::protocol::kNtpHeaderSize, '\0');
    char *data = packet.data();
    data[0] = static_cast<char>(((leapIndicator & 0x03) << 6) | ((version & 0x07) << 3)
                                | (mode & 0x07));
    data[1] = static_cast<char>(stratum);
    data[2] = 6;
    data[3] = static_cast<char>(-20);

    auto writeBe64 = [data](int offset, std::int64_t value) {
        const auto raw = static_cast<std::uint64_t>(value);
        for (int i = 0; i < 8; ++i) {
            data[offset + i] = static_cast<char>((raw >> (56 - 8 * i)) & 0xFF);
        }
    };
    writeBe64(24, originNtp);
    writeBe64(32, receiveNtp);
    writeBe64(40, transmitNtp);
    return packet;
}

} // namespace

// ---------------------------------------------------------------- 偏差策略

void ClockTest::skewWithinNoiseIsIgnored()
{
    // 旧实现是"偏差 > 10 毫秒就改钟"，等于每次同步都重写一次系统时钟。
    const core::ClockSkewDecision decision =
        core::evaluateClockSkew(1700000000000LL, 1700000000400LL,
                                 core::ClockSyncMode::Automatic);
    QCOMPARE(decision.verdict, core::ClockSkewVerdict::Ignore);
    QCOMPARE(decision.reason, core::ClockSkewReason::WithinNoise);
    QCOMPARE(decision.deltaMs, 400LL);
}

void ClockTest::skewForwardWithinLimitIsAccepted()
{
    const core::ClockSkewDecision decision =
        core::evaluateClockSkew(1700000000000LL, 1700000000000LL + 2 * kMinute,
                                 core::ClockSyncMode::Automatic);
    QCOMPARE(decision.verdict, core::ClockSkewVerdict::Accept);
    QCOMPARE(decision.reason, core::ClockSkewReason::None);
    QCOMPARE(decision.deltaMs, 2 * kMinute);
}

void ClockTest::skewForwardOverLimitIsRefused()
{
    // 超过 24 小时的前向偏差不可能是正常的网络时延，只可能是伪造的应答。
    const core::ClockSkewDecision decision =
        core::evaluateClockSkew(1700000000000LL, 1700000000000LL + 25 * kHour,
                                 core::ClockSyncMode::Automatic);
    QCOMPARE(decision.verdict, core::ClockSkewVerdict::Refuse);
    QCOMPARE(decision.reason, core::ClockSkewReason::ForwardTooLarge);
}

void ClockTest::skewBackwardOverAutomaticLimitIsRefused()
{
    // 自动路径只给 5 分钟的回拨窗口：回拨能让过期证书重新有效。
    const core::ClockSkewDecision decision =
        core::evaluateClockSkew(1700000000000LL, 1700000000000LL - 6 * kMinute,
                                 core::ClockSyncMode::Automatic);
    QCOMPARE(decision.verdict, core::ClockSkewVerdict::Refuse);
    QCOMPARE(decision.reason, core::ClockSkewReason::BackwardTooLarge);
}

void ClockTest::skewBackwardWithinAutomaticLimitIsRefusedButManualAccepts()
{
    // 同一个 30 分钟的回拨：自动路径拒绝，用户自己点的路径接受。
    const std::int64_t local = 1700000000000LL;
    const std::int64_t server = local - 30 * kMinute;

    const core::ClockSkewDecision automatic =
        core::evaluateClockSkew(local, server, core::ClockSyncMode::Automatic);
    QCOMPARE(automatic.verdict, core::ClockSkewVerdict::Refuse);
    QCOMPARE(automatic.reason, core::ClockSkewReason::BackwardTooLarge);

    const core::ClockSkewDecision manual =
        core::evaluateClockSkew(local, server, core::ClockSyncMode::Manual);
    QCOMPARE(manual.verdict, core::ClockSkewVerdict::Accept);
    QCOMPARE(manual.reason, core::ClockSkewReason::None);
}

void ClockTest::skewBackwardOverManualLimitIsRefusedInBothModes()
{
    // 手动路径的回拨窗口虽然放宽到 1 小时，但仍然封顶：更大的偏差只能由操作系统
    // 自己的时间设置纠正，不能靠一条没有认证的 UDP 应答。
    const std::int64_t local = 1700000000000LL;
    const std::int64_t server = local - 2 * kHour;

    for (const core::ClockSyncMode mode :
         {core::ClockSyncMode::Automatic, core::ClockSyncMode::Manual}) {
        const core::ClockSkewDecision decision = core::evaluateClockSkew(local, server, mode);
        QCOMPARE(decision.verdict, core::ClockSkewVerdict::Refuse);
        QCOMPARE(decision.reason, core::ClockSkewReason::BackwardTooLarge);
    }
}

void ClockTest::skewBoundariesAreExact()
{
    const core::ClockSkewPolicy policy;
    const std::int64_t local = 1700000000000LL;

    // 恰好等于噪声阈值：仍然忽略（不动时钟）。
    QCOMPARE(core::evaluateClockSkew(local, local + policy.ignoreThresholdMs,
                                     core::ClockSyncMode::Automatic).verdict,
             core::ClockSkewVerdict::Ignore);

    // 恰好等于前向上限：接受（再大 1 毫秒才拒绝）。
    QCOMPARE(core::evaluateClockSkew(local, local + policy.maxForwardSkewMs,
                                     core::ClockSyncMode::Automatic).verdict,
             core::ClockSkewVerdict::Accept);
    QCOMPARE(core::evaluateClockSkew(local, local + policy.maxForwardSkewMs + 1,
                                     core::ClockSyncMode::Automatic).verdict,
             core::ClockSkewVerdict::Refuse);

    // 恰好等于自动模式的回拨上限：接受。
    QCOMPARE(core::evaluateClockSkew(local, local - policy.maxBackwardSkewMs,
                                     core::ClockSyncMode::Automatic).verdict,
             core::ClockSkewVerdict::Accept);
    QCOMPARE(core::evaluateClockSkew(local, local - policy.maxBackwardSkewMs - 1,
                                     core::ClockSyncMode::Automatic).verdict,
             core::ClockSkewVerdict::Refuse);
}

// ------------------------------------------------------------ NTP 应答校验

void ClockTest::replyShorterThanHeaderIsRejected()
{
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(QByteArray(47, '\0'), 12345, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::TooShort);
}

void ClockTest::replyFromClientModeIsRejected()
{
    // mode=3 是客户端报文，不是应答。
    const QByteArray reply = makeReply(0, 4, 3, 2, 111, 222, 333);
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, 111, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::NotServerMode);
}

void ClockTest::replyWithWrongVersionIsRejected()
{
    const QByteArray reply = makeReply(0, 3, 4, 2, 111, 222, 333);
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, 111, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::UnsupportedVersion);
}

void ClockTest::replyWithLeapIndicatorThreeIsRejected()
{
    // LI=3 表示服务器自己的时钟未同步（闰秒未处理）。
    const QByteArray reply = makeReply(3, 4, 4, 2, 111, 222, 333);
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, 111, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::Unsynced);
}

void ClockTest::replyWithZeroStratumIsRejected()
{
    // stratum=0 是 Kiss-o'-Death：服务器明确拒绝服务。
    const QByteArray reply = makeReply(0, 4, 4, 0, 111, 222, 333);
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, 111, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::KissOfDeath);
}

void ClockTest::replyWithStratumAboveFifteenIsRejected()
{
    // stratum 16 是保留值，17 及以上是未定义。
    const QByteArray reply = makeReply(0, 4, 4, 16, 111, 222, 333);
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, 111, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::Unsynced);
}

void ClockTest::replyWithForeignOriginIsRejected()
{
    // origin 必须逐位等于我们发出的发送时刻：不是给这次请求的应答一律拒绝。
    const QByteArray reply = makeReply(0, 4, 4, 2, 999, 222, 333);
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, 111, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::OriginMismatch);
}

void ClockTest::replyWithZeroTransmitIsRejected()
{
    const QByteArray reply = makeReply(0, 4, 4, 2, 111, 222, 0);
    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, 111, 1700000000000LL);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::ZeroTransmit);
}

void ClockTest::validReplyYieldsServerTimeAndRoundTrip()
{
    // 构造一次"服务端比客户端快 1 秒"的同步：
    //   t1 客户端发出 = 0        （客户端时钟）
    //   t2 服务器收到 = 1050     （服务器时钟 = 客户端 + 1000，往返各 50ms）
    //   t3 服务器发出 = 1060
    //   t4 客户端收到 = 110
    // 由此 offset = ((1050-0) + (1060-110))/2 = 1000，roundTrip = (110-0) - (1060-1050) = 100。
    const std::int64_t t1 = 1700000000000LL;
    const std::int64_t t2 = t1 + 1050;
    const std::int64_t t3 = t1 + 1060;
    const std::int64_t t4 = t1 + 110;

    const std::int64_t origin = core::protocol::unixMsToNtpTimestamp(t1);
    const QByteArray reply = makeReply(0, 4, 4, 2, origin,
                                       core::protocol::unixMsToNtpTimestamp(t2),
                                       core::protocol::unixMsToNtpTimestamp(t3));

    const core::protocol::NtpReplyDecision decision =
        core::protocol::evaluateNtpReply(reply, origin, t4);
    QCOMPARE(decision.verdict, core::protocol::NtpReplyVerdict::Accept);
    QCOMPARE(decision.originNtp, origin);
    // NTP 分数秒的换算有不到 1 毫秒的截断误差。
    QVERIFY(std::llabs(decision.serverTimeMs - (t4 + 1000)) <= 2);
    QVERIFY(std::llabs(decision.roundTripMs - 100) <= 2);
}

// -------------------------------------------------- 请求构造与时间戳换算

void ClockTest::requestHasClientLayout()
{
    const std::int64_t transmit = core::protocol::unixMsToNtpTimestamp(1700000000000LL);
    const QByteArray request = core::protocol::buildNtpRequest(transmit);
    QCOMPARE(request.size(), core::protocol::kNtpHeaderSize);

    const auto first = static_cast<unsigned char>(request.at(0));
    QCOMPARE(int((first >> 3) & 0x07), 4);  // version
    QCOMPARE(int(first & 0x07), 3);         // mode = client
    QCOMPARE(int(static_cast<unsigned char>(request.at(1))), 0);  // stratum

    // origin 与 receive 在请求里必须为 0；transmit 放我们自己的发送时刻。
    QCOMPARE(request.at(24), '\0');
    QCOMPARE(request.at(32), '\0');
    std::uint64_t readTransmit = 0;
    for (int i = 0; i < 8; ++i) {
        readTransmit = (readTransmit << 8)
                       | static_cast<std::uint64_t>(static_cast<unsigned char>(request.at(40 + i)));
    }
    QCOMPARE(static_cast<std::int64_t>(readTransmit), transmit);
}

void ClockTest::ntpTimestampRoundTripKeepsMilliseconds()
{
    for (const std::int64_t unixMs : {0LL, 1LL, 999LL, 1700000000000LL,
                                      1700000000123LL}) {
        const std::int64_t ntp = core::protocol::unixMsToNtpTimestamp(unixMs);
        const std::int64_t back = core::protocol::ntpToUnixMs(ntp);
        QVERIFY(std::llabs(back - unixMs) <= 1);
    }
}

QTEST_APPLESS_MAIN(ClockTest)

#include "tst_clock.moc"
