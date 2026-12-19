#include "lib/base64/include/base64.h"
#include <array>

char *encode_base64(const uint8_t *in, size_t len)
{
    const char *dict = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
    size_t tail = len % 3;
    size_t count = len - tail;
    uint32_t en;
    // 4 output chars per 3 input bytes, plus the terminator: `len << 1` was too small
    // for len = 1, 2 and 4 (wrote 5, 5 and 9 bytes into 2, 4 and 8).
    char *out = new char[4 * ((len + 2) / 3) + 1];
    size_t out_len = 0;
    for (size_t i = 0; i < count; i += 3, out_len += 4) {
        en = ((in[i] << 16) & 0xff0000) + ((in[i + 1] << 8) & 0xff00) + (in[i + 2] & 0xff);
        out[out_len] = dict[(en >> 18) & 0x3f];
        out[out_len + 1] = dict[(en >> 12) & 0x3f];
        out[out_len + 2] = dict[(en >> 6) & 0x3f];
        out[out_len + 3] = dict[en & 0x3f];
    }
    if (tail == 1) {
        en = in[len - 1];
        out[out_len++] = dict[en >> 2];
        out[out_len++] = dict[(en << 4) & 0x3f];
        out[out_len++] = '=';
        out[out_len++] = '=';
    } else if (tail == 2) {
        en = (in[len - 2] << 8) + in[len - 1];
        out[out_len++] = dict[en >> 10];
        out[out_len++] = dict[(en >> 4) & 0x3f];
        out[out_len++] = dict[(en << 2) & 0x3f];
        out[out_len++] = '=';
    }
    out[out_len] = 0;
    return out;
}

uint8_t *decode_base64(const char *in, size_t len, size_t *olen)
{
    static constexpr std::array<uint8_t, 128> dict = [] {
        std::array<uint8_t, 128> d{};
        for (std::size_t i = 0; i < d.size(); ++i) d[i] = 127;   // 替代 d.fill(127)
        for (int c = 'A'; c <= 'Z'; ++c) d[c] = static_cast<uint8_t>(c - 'A');
        for (int c = 'a'; c <= 'z'; ++c) d[c] = static_cast<uint8_t>(c - 'a' + 26);
        for (int c = '0'; c <= '9'; ++c) d[c] = static_cast<uint8_t>(c - '0' + 52);
        d['+'] = 62; d['/'] = 63; d['='] = 64;
        return d;
    }();

    size_t out_len = 0;
    size_t i;
    uint8_t c1, c2;
    *olen = 0;

    if ((len & 0x3) != 0) {
        return nullptr;
    }

    for (i = 0; i < len; i++) {
        const uint8_t u = static_cast<uint8_t>(in[i]);
        if (u >= dict.size()) {
            return nullptr;
        }
        if (dict[u] == 127) {
            return nullptr;
        }
    }
    // R2-P3-05：'=' 只能出现在最后一组，且只能是第 3/4 个字符（位置 2/3）。
    // 合法尾部形如 "xx==" 或 "xxx="；"A==="、"AB=C"、中部出现 '=' 都是非法串，
    // 旧实现不校验位置，会把畸形输入解出错误字节。
    for (i = 0; i < len; ++i) {
        const uint8_t u = static_cast<uint8_t>(in[i]);
        if (dict[u] != 64) {
            continue;
        }
        const size_t groupPos = i % 4;
        const bool lastGroup = (i + 4 > len);
        if (!lastGroup || (groupPos != 2 && groupPos != 3)) {
            return nullptr;
        }
        if (groupPos == 2 && i + 1 < len && static_cast<uint8_t>(in[i + 1]) != '=') {
            return nullptr;  // "xx=y" 非法：第 3 字符为 '=' 时第 4 必须也是 '='
        }
        // 第 4 字符为 '=' 时，第 3 字符可以是数据或 '='；二者都合法。
    }
    uint8_t *out = new uint8_t[len];
    for (i = 0; i < len; i += 4) {
        // 前置检查已保证每个字节转成 uint8_t 后都 < dict.size()，
        // 这里显式转成 uint8_t 再索引，避免 signed char 为负时被隐式放大成巨大下标。
        c1 = dict[static_cast<uint8_t>(in[i])];
        c2 = dict[static_cast<uint8_t>(in[i + 1])];
        out[out_len++] = (c1 << 2) | (c2 >> 4);
        c1 = c2;
        c2 = dict[static_cast<uint8_t>(in[i + 2])];
        if (c2 != 64) {
            out[out_len++] = ((c1 & 0xf) << 4) | (c2 >> 2);
            c1 = c2;
            c2 = dict[static_cast<uint8_t>(in[i + 3])];
            if (c2 != 64) {
                out[out_len++] = ((c1 & 0x3) << 6) | c2;
            }
        }
    }
    *olen = out_len;
    return out;
}
