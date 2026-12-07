#include "core/update/ed25519.h"

#include <QCryptographicHash>

#include <array>
#include <cstdint>
#include <cstring>

// radix-2^51 字段乘法需要 64x64 -> 128 位的乘加。GCC/Clang 直接有 __int128；
// MSVC 没有该类型，用 x64 intrinsics 拼一个等价的有符号 128 位整数，
// 让算法主体在两种工具链下完全一致。正确性由 RFC 8032 官方向量在两种
// 工具链下分别验证（tst_ed25519）。
#if defined(__SIZEOF_INT128__)
using i128 = __int128;
inline i128 mulInt64(int64_t a, int64_t b)
{
    return static_cast<i128>(a) * static_cast<i128>(b);
}
#else
#  if !defined(_M_X64)
#    error "Ed25519 verifier needs a 64-bit toolchain (MSVC x64 or GCC/Clang with __int128)."
#  endif
#  include <intrin.h>

// 128 位有符号整数：低 64 位按无符号存，高 64 位按有符号存。
class i128
{
public:
    uint64_t lo = 0;
    int64_t hi = 0;

    i128() = default;
    i128(int64_t v) : lo(static_cast<uint64_t>(v)), hi(v >> 63) {}

    static i128 from(uint64_t low, int64_t high)
    {
        i128 r;
        r.lo = low;
        r.hi = high;
        return r;
    }

    i128 &operator+=(const i128 &o)
    {
        const uint64_t old = lo;
        lo += o.lo;
        hi += o.hi + (lo < old ? 1 : 0);
        return *this;
    }

    i128 &operator-=(const i128 &o)
    {
        const uint64_t old = lo;
        lo -= o.lo;
        hi -= o.hi + (lo > old ? 1 : 0);
        return *this;
    }

    // 本文件里 n 恒为 51，落在 (0, 64) 内，不会触发 0/64 移位的未定义行为。
    i128 operator>>(int n) const
    {
        return from((lo >> n) | (static_cast<uint64_t>(hi) << (64 - n)), hi >> n);
    }

    i128 operator<<(int n) const
    {
        return from(lo << n, (hi << n) | static_cast<int64_t>(lo >> (64 - n)));
    }

    explicit operator int64_t() const { return static_cast<int64_t>(lo); }
};

inline i128 operator-(const i128 &a, const i128 &b)
{
    i128 r = a;
    r -= b;
    return r;
}

// m 是小正整数（19 或 1），乘积不会溢出 128 位。
inline i128 operator*(const i128 &v, int m)
{
    uint64_t high = 0;
    const uint64_t low = _umul128(v.lo, static_cast<uint64_t>(m), &high);
    return i128::from(low, v.hi * m + static_cast<int64_t>(high));
}

inline i128 mulInt64(int64_t a, int64_t b)
{
    int64_t high = 0;
    const int64_t low = _mul128(a, b, &high);
    return i128::from(static_cast<uint64_t>(low), high);
}
#endif

namespace core::update {
namespace {

using fe = std::array<int64_t, 5>;

constexpr int64_t kMask51 = (int64_t{1} << 51) - 1;

// p = 2^255 - 19，radix-2^51 表示。
constexpr fe kP = {kMask51, kMask51, kMask51, kMask51, kMask51 - 18};
constexpr fe kZero = {0, 0, 0, 0, 0};
constexpr fe kOne = {1, 0, 0, 0, 0};

// d = -121665/121666 mod p，2d，sqrt(-1)，以及基点 B 的仿射坐标。
constexpr fe kD = {929955233495203, 466365720129213, 1662059464998953,
                   2033849074728123, 1442794654840575};
constexpr fe k2D = {1859910466990425, 932731440258426, 1072319116312658,
                    1815898335770999, 633789495995903};
constexpr fe kSqrtM1 = {1718705420411056, 234908883556509, 2233514472574048,
                        2117202627021982, 765476049583133};
constexpr fe kBaseX = {1738742601995546, 1146398526822698, 2070867633025821,
                       562264141797630, 587772402128613};
constexpr fe kBaseY = {1801439850948184, 1351079888211148, 450359962737049,
                       900719925474099, 1801439850948198};

// p-2 = 0x7fff...ffeb（小端）；(p-5)/8 = 0x0fff...fffd。
constexpr uint8_t kExpInvert[32] = {
    0xeb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f,
};
constexpr uint8_t kExpSqrt[32] = {
    0xfd, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0f,
};
// 群阶 L = 2^252 + 27742317777372353535851937790883648493。
constexpr uint8_t kOrderL[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
};

void carry(fe &h)
{
    // 两三轮足以把进位传播到所有 limb；第 5 个 limb 的进位按 2^255 = 19 折回。
    for (int pass = 0; pass < 3; ++pass) {
        for (int i = 0; i < 5; ++i) {
            const i128 c = h[i] >> 51;
            h[i] = static_cast<int64_t>(static_cast<i128>(h[i]) - (c << 51));
            h[(i + 1) % 5] += static_cast<int64_t>(c * (i == 4 ? 19 : 1));
        }
    }
}

void feAdd(fe &h, const fe &f, const fe &g)
{
    for (int i = 0; i < 5; ++i) {
        h[i] = f[i] + g[i];
    }
}

void feSub(fe &h, const fe &f, const fe &g)
{
    for (int i = 0; i < 5; ++i) {
        h[i] = f[i] - g[i];
    }
}

void feNeg(fe &h, const fe &f)
{
    for (int i = 0; i < 5; ++i) {
        h[i] = -f[i];
    }
}

void feMul(fe &h, const fe &f, const fe &g)
{
    i128 t[10] = {};
    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 5; ++j) {
            t[i + j] += mulInt64(f[i], g[j]);
        }
    }
    // limb 5..9 折回：2^(51*5) = 2^255 ≡ 19 (mod p)。
    for (int i = 0; i < 5; ++i) {
        t[i] += t[i + 5] * 19;
    }
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < 5; ++i) {
            const i128 c = t[i] >> 51;
            t[i] -= c << 51;
            t[(i + 1) % 5] += c * (i == 4 ? 19 : 1);
        }
    }
    for (int i = 0; i < 5; ++i) {
        h[i] = static_cast<int64_t>(t[i]);
    }
}

void feSquare(fe &h, const fe &f)
{
    feMul(h, f, f);
}

bool feLessThanP(const fe &f)
{
    fe c = f;
    carry(c);
    for (int i = 4; i >= 0; --i) {
        if (c[i] < kP[i]) {
            return true;
        }
        if (c[i] > kP[i]) {
            return false;
        }
    }
    return false; // 等于 p
}

void feReduce(fe &h)
{
    carry(h);
    for (int i = 0; i < 2; ++i) {
        if (feLessThanP(h)) {
            break;
        }
        feSub(h, h, kP);
    }
    carry(h);
}

bool feIsZero(const fe &f)
{
    fe c = f;
    carry(c);
    for (int i = 0; i < 5; ++i) {
        if (c[i] != 0) {
            return false;
        }
    }
    return true;
}

bool feEqual(const fe &a, const fe &b)
{
    fe diff;
    feSub(diff, a, b);
    return feIsZero(diff);
}

// 平方幂：h = base^exp，exp 为小端字节数组，只取 bits 位。
void fePow(fe &h, const fe &base, const uint8_t *exp, int bits)
{
    fe result = kOne;
    for (int i = bits - 1; i >= 0; --i) {
        feSquare(result, result);
        if ((exp[i / 8] >> (i % 8)) & 1) {
            feMul(result, result, base);
        }
    }
    h = result;
}

void feInvert(fe &h, const fe &f)
{
    fePow(h, f, kExpInvert, 255);
}

// 小端 32 字节 → radix-2^51 limbs。字节边界与 limb 边界不重合，
// 所以每个 limb 从 floor(51*i/8) 起取 7 字节再右移 51*i%8 位。
void feFromBytes(fe &h, const uint8_t s[32])
{
    for (int i = 0; i < 5; ++i) {
        const int bitStart = 51 * i;
        uint64_t v = 0;
        // 读满 8 字节：7 字节在 limb 起点偏移 6 位时只剩 50 位，
        // 会丢掉 limb 的第 51 位（表现为公钥编码差一个 bit）。
        for (int b = 0; b < 8; ++b) {
            const int idx = bitStart / 8 + b;
            if (idx < 32) {
                v |= static_cast<uint64_t>(s[idx]) << (8 * b);
            }
        }
        v >>= bitStart % 8;
        h[i] = static_cast<int64_t>(v & static_cast<uint64_t>(kMask51));
    }
}

// 假定 f 已经 canonical（0 <= f < p）。
void feToBytes(uint8_t s[32], const fe &f)
{
    std::memset(s, 0, 32);
    for (int i = 0; i < 5; ++i) {
        const uint64_t v = static_cast<uint64_t>(f[i]);
        for (int b = 0; b < 51; ++b) {
            if ((v >> b) & 1) {
                const int bit = 51 * i + b;
                s[bit / 8] |= static_cast<uint8_t>(1u << (bit % 8));
            }
        }
    }
}

// 扩展 Edwards 坐标 (X:Y:Z:T)，x = X/Z, y = Y/Z, xy = T/Z。
struct Point {
    fe X;
    fe Y;
    fe Z;
    fe T;
};

Point basePoint()
{
    Point b;
    b.X = kBaseX;
    b.Y = kBaseY;
    b.Z = kOne;
    feMul(b.T, kBaseX, kBaseY);
    return b;
}

Point identityPoint()
{
    return Point{kZero, kOne, kOne, kZero};
}

// add-2008-hwcd：完整公式，P == Q 时也成立，因此倍点直接复用。
void pointAdd(Point &h, const Point &f, const Point &g)
{
    fe A, B, C, D, E, F, G, H, t1, t2;
    feSub(t1, f.Y, f.X);
    feSub(t2, g.Y, g.X);
    feMul(A, t1, t2);
    feAdd(t1, f.Y, f.X);
    feAdd(t2, g.Y, g.X);
    feMul(B, t1, t2);
    feMul(t1, f.T, g.T);
    feMul(C, k2D, t1);
    feMul(D, f.Z, g.Z);
    feAdd(D, D, D);
    feSub(E, B, A);
    feSub(F, D, C);
    feAdd(G, D, C);
    feAdd(H, B, A);
    feMul(h.X, E, F);
    feMul(h.Y, G, H);
    feMul(h.T, E, H);
    feMul(h.Z, F, G);
}

void scalarMul(Point &out, const uint8_t scalar[32], const Point &base)
{
    Point r = identityPoint();
    for (int i = 252; i >= 0; --i) {
        pointAdd(r, r, r); // 倍点
        if ((scalar[i / 8] >> (i % 8)) & 1) {
            Point tmp;
            pointAdd(tmp, r, base);
            r = tmp;
        }
    }
    out = r;
}

// 从 32 字节压缩点还原 Edwards 点；失败返回 false。
bool pointFromBytes(Point &p, const uint8_t s[32])
{
    uint8_t yBytes[32];
    std::memcpy(yBytes, s, 32);
    yBytes[31] &= 0x7f; // 最高位只是 x 的符号位
    fe y;
    feFromBytes(y, yBytes);
    if (!feLessThanP(y)) {
        return false;
    }

    fe y2, u, v, v3, v7, t, x, x2, check;
    feSquare(y2, y);
    feSub(u, y2, kOne);             // u = y^2 - 1
    feMul(v, kD, y2);
    feAdd(v, v, kOne);              // v = d*y^2 + 1
    feSquare(v3, v);
    feMul(v3, v3, v);               // v^3
    feSquare(v7, v3);
    feMul(v7, v7, v);               // v^7
    feMul(t, u, v7);
    fePow(x, t, kExpSqrt, 252);     // (u*v^7)^((p-5)/8)
    feMul(x, x, v3);
    feMul(x, x, u);                 // x = u*v^3*(u*v^7)^((p-5)/8)

    feMul(check, v, x);
    feSquare(x2, x);
    feMul(check, v, x2);            // v*x^2
    if (!feEqual(check, u)) {
        feMul(x, x, kSqrtM1);
        feMul(check, v, x);
        feSquare(x2, x);
        feMul(check, v, x2);
        if (!feEqual(check, u)) {
            return false;
        }
    }

    const bool sign = (s[31] >> 7) != 0;
    fe xc = x;
    carry(xc);
    const bool odd = (xc[0] & 1) != 0;
    if (feIsZero(x) && sign) {
        return false; // 非规范编码
    }
    if (odd != sign) {
        feNeg(x, x);
    }

    p.X = x;
    p.Y = y;
    p.Z = kOne;
    feMul(p.T, x, y);
    return true;
}

void pointToBytes(uint8_t s[32], const Point &p)
{
    fe inv, x, y;
    feInvert(inv, p.Z);
    feMul(x, p.X, inv);
    feMul(y, p.Y, inv);
    feReduce(x);
    feReduce(y);
    feToBytes(s, y);
    fe xc = x;
    carry(xc);
    s[31] |= static_cast<uint8_t>((xc[0] & 1) << 7);
}

int cmp256(const uint8_t a[32], const uint8_t b[32])
{
    for (int i = 31; i >= 0; --i) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}

// 33 字节版：左移 8 位后最高位最多到 15，需要多一个字节。
int cmp33(const uint8_t a[33], const uint8_t b[33])
{
    for (int i = 32; i >= 0; --i) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}

void sub33(uint8_t a[33], const uint8_t b[33])
{
    int borrow = 0;
    for (int i = 0; i < 33; ++i) {
        int v = static_cast<int>(a[i]) - static_cast<int>(b[i]) - borrow;
        if (v < 0) {
            v += 256;
            borrow = 1;
        } else {
            borrow = 0;
        }
        a[i] = static_cast<uint8_t>(v);
    }
}

void scalarModL(uint8_t out[32], const uint8_t in[64])
{
    uint8_t l33[33] = {};
    std::memcpy(l33, kOrderL, 32);

    uint8_t r[32] = {};
    // 从最高字节往低字节累积：r = (r << 8) | in[i]。
    for (int i = 63; i >= 0; --i) {
        uint8_t t[33] = {};
        std::memcpy(t + 1, r, 32); // t = r << 8
        t[0] = in[i];              // t = (r << 8) | byte
        int hi = t[32];
        while (hi-- > 0) {
            sub33(t, l33);
        }
        while (cmp33(t, l33) >= 0) {
            sub33(t, l33);
        }
        std::memcpy(r, t, 32);
    }
    std::memcpy(out, r, 32);
}

} // namespace

bool verifyEd25519(const QByteArray &message, const QByteArray &signature,
                   const QByteArray &publicKey)
{
    if (signature.size() != 64 || publicKey.size() != 32) {
        return false;
    }

    uint8_t s[32], rBytes[32], aBytes[32];
    std::memcpy(s, signature.constData() + 32, 32);
    std::memcpy(rBytes, signature.constData(), 32);
    std::memcpy(aBytes, publicKey.constData(), 32);

    // S 必须规范：< L，否则同一签名可对应多个标量。
    if (cmp256(s, kOrderL) >= 0) {
        return false;
    }

    Point R, A;
    if (!pointFromBytes(R, rBytes) || !pointFromBytes(A, aBytes)) {
        return false;
    }

    QByteArray signedData;
    signedData.reserve(64 + message.size());
    signedData.append(reinterpret_cast<const char *>(rBytes), 32);
    signedData.append(reinterpret_cast<const char *>(aBytes), 32);
    signedData.append(message);
    const QByteArray digest =
        QCryptographicHash::hash(signedData, QCryptographicHash::Sha512);
    if (digest.size() != 64) {
        return false;
    }

    uint8_t k[32];
    scalarModL(k, reinterpret_cast<const uint8_t *>(digest.constData()));

    const Point B = basePoint();
    Point sB, kA, sum;
    scalarMul(sB, s, B);   // [S]B
    scalarMul(kA, k, A);   // [k]A
    pointAdd(sum, R, kA);  // R + [k]A

    uint8_t left[32], right[32];
    pointToBytes(left, sB);
    pointToBytes(right, sum);
    return std::memcmp(left, right, 32) == 0;
}

QByteArray trustedUpdatePublicKey()
{
    // openssl genpkey -algorithm ED25519 生成；取公钥 DER 末 32 字节。
    // 私钥留在发布流程中，不进仓库。
    static const QByteArray key = QByteArray::fromHex(
        "d9ca94daa8337f5ef6a53b580b3633ebb9a8c977a931c554c59f59d98c0db8a6");
    return key;
}

QByteArray manifestSigningMessage(const QString &version, const QString &downloadUrl,
                                  const QString &sha256, const QString &platform)
{
    // 字段值里不能有换行：否则 "version=1.0\nplatform=..." 可以换个边界解释，
    // 签名覆盖的就不是用户看到的那份清单了。
    const auto safe = [](const QString &s) {
        return !s.contains(QLatin1Char('\n')) && !s.contains(QLatin1Char('\r'));
    };
    if (!safe(version) || !safe(downloadUrl) || !safe(sha256) || !safe(platform)) {
        return {};
    }
    return (QStringLiteral("version=") + version + QLatin1Char('\n')
            + QStringLiteral("downloadUrl=") + downloadUrl + QLatin1Char('\n')
            + QStringLiteral("sha256=") + sha256 + QLatin1Char('\n')
            + QStringLiteral("platform=") + platform)
        .toUtf8();
}

} // namespace core::update
