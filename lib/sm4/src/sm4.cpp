#include "lib/sm4/include/sm4.h"
#include "lib/base64/include/base64.h"
#include <QByteArray>
#include <QString>
#include <QDebug>

#include <algorithm>
#include <cstring>

static const uint8_t SM4_S[256] = {
    0xD6, 0x90, 0xE9, 0xFE, 0xCC, 0xE1, 0x3D, 0xB7, 0x16, 0xB6, 0x14, 0xC2,
    0x28, 0xFB, 0x2C, 0x05, 0x2B, 0x67, 0x9A, 0x76, 0x2A, 0xBE, 0x04, 0xC3,
    0xAA, 0x44, 0x13, 0x26, 0x49, 0x86, 0x06, 0x99, 0x9C, 0x42, 0x50, 0xF4,
    0x91, 0xEF, 0x98, 0x7A, 0x33, 0x54, 0x0B, 0x43, 0xED, 0xCF, 0xAC, 0x62,
    0xE4, 0xB3, 0x1C, 0xA9, 0xC9, 0x08, 0xE8, 0x95, 0x80, 0xDF, 0x94, 0xFA,
    0x75, 0x8F, 0x3F, 0xA6, 0x47, 0x07, 0xA7, 0xFC, 0xF3, 0x73, 0x17, 0xBA,
    0x83, 0x59, 0x3C, 0x19, 0xE6, 0x85, 0x4F, 0xA8, 0x68, 0x6B, 0x81, 0xB2,
    0x71, 0x64, 0xDA, 0x8B, 0xF8, 0xEB, 0x0F, 0x4B, 0x70, 0x56, 0x9D, 0x35,
    0x1E, 0x24, 0x0E, 0x5E, 0x63, 0x58, 0xD1, 0xA2, 0x25, 0x22, 0x7C, 0x3B,
    0x01, 0x21, 0x78, 0x87, 0xD4, 0x00, 0x46, 0x57, 0x9F, 0xD3, 0x27, 0x52,
    0x4C, 0x36, 0x02, 0xE7, 0xA0, 0xC4, 0xC8, 0x9E, 0xEA, 0xBF, 0x8A, 0xD2,
    0x40, 0xC7, 0x38, 0xB5, 0xA3, 0xF7, 0xF2, 0xCE, 0xF9, 0x61, 0x15, 0xA1,
    0xE0, 0xAE, 0x5D, 0xA4, 0x9B, 0x34, 0x1A, 0x55, 0xAD, 0x93, 0x32, 0x30,
    0xF5, 0x8C, 0xB1, 0xE3, 0x1D, 0xF6, 0xE2, 0x2E, 0x82, 0x66, 0xCA, 0x60,
    0xC0, 0x29, 0x23, 0xAB, 0x0D, 0x53, 0x4E, 0x6F, 0xD5, 0xDB, 0x37, 0x45,
    0xDE, 0xFD, 0x8E, 0x2F, 0x03, 0xFF, 0x6A, 0x72, 0x6D, 0x6C, 0x5B, 0x51,
    0x8D, 0x1B, 0xAF, 0x92, 0xBB, 0xDD, 0xBC, 0x7F, 0x11, 0xD9, 0x5C, 0x41,
    0x1F, 0x10, 0x5A, 0xD8, 0x0A, 0xC1, 0x31, 0x88, 0xA5, 0xCD, 0x7B, 0xBD,
    0x2D, 0x74, 0xD0, 0x12, 0xB8, 0xE5, 0xB4, 0xB0, 0x89, 0x69, 0x97, 0x4A,
    0x0C, 0x96, 0x77, 0x7E, 0x65, 0xB9, 0xF1, 0x09, 0xC5, 0x6E, 0xC6, 0x84,
    0x18, 0xF0, 0x7D, 0xEC, 0x3A, 0xDC, 0x4D, 0x20, 0x79, 0xEE, 0x5F, 0x3E,
    0xD7, 0xCB, 0x39, 0x48
};

static inline uint32_t rotl(uint32_t a, uint8_t n)
{
    return (a << n) | (a >> (32 - n));
}

static inline uint32_t SM4_T_non_lin_sub(uint32_t X)
{
    uint32_t t = 0;

    t |= ((uint32_t)SM4_S[(uint8_t)(X >> 24)]) << 24;
    t |= ((uint32_t)SM4_S[(uint8_t)(X >> 16)]) << 16;
    t |= ((uint32_t)SM4_S[(uint8_t)(X >> 8)]) << 8;
    t |= SM4_S[(uint8_t)X];

    return t;
}

static inline uint32_t SM4_T_slow(uint32_t X)
{
    uint32_t t = SM4_T_non_lin_sub(X);

    /*
     * L linear transform
     */
    return t ^ rotl(t, 2) ^ rotl(t, 10) ^ rotl(t, 18) ^ rotl(t, 24);
}

static inline uint32_t SM4_key_sub(uint32_t X)
{
    uint32_t t = SM4_T_non_lin_sub(X);

    return t ^ rotl(t, 13) ^ rotl(t, 23);
}

static inline uint32_t load_u32_be(const uint8_t *b, uint32_t n)
{
    return ((uint32_t)b[4 * n] << 24) |
           ((uint32_t)b[4 * n + 1] << 16) |
           ((uint32_t)b[4 * n + 2] << 8) |
           ((uint32_t)b[4 * n + 3]);
}

static inline void store_u32_be(uint32_t v, uint8_t *b)
{
    b[0] = (uint8_t)(v >> 24);
    b[1] = (uint8_t)(v >> 16);
    b[2] = (uint8_t)(v >> 8);
    b[3] = (uint8_t)(v);
}

int sm4_set_key(const uint8_t *key, SM4_KEY *ks)
{
    /*
     * Family Key
     */
    static const uint32_t FK[4] =
        { 0xa3b1bac6, 0x56aa3350, 0x677d9197, 0xb27022dc };

    /*
     * Constant Key
     */
    static const uint32_t CK[32] = {
        0x00070E15, 0x1C232A31, 0x383F464D, 0x545B6269,
        0x70777E85, 0x8C939AA1, 0xA8AFB6BD, 0xC4CBD2D9,
        0xE0E7EEF5, 0xFC030A11, 0x181F262D, 0x343B4249,
        0x50575E65, 0x6C737A81, 0x888F969D, 0xA4ABB2B9,
        0xC0C7CED5, 0xDCE3EAF1, 0xF8FF060D, 0x141B2229,
        0x30373E45, 0x4C535A61, 0x686F767D, 0x848B9299,
        0xA0A7AEB5, 0xBCC3CAD1, 0xD8DFE6ED, 0xF4FB0209,
        0x10171E25, 0x2C333A41, 0x484F565D, 0x646B7279
    };

    uint32_t K[4];
    int i;

    K[0] = load_u32_be(key, 0) ^ FK[0];
    K[1] = load_u32_be(key, 1) ^ FK[1];
    K[2] = load_u32_be(key, 2) ^ FK[2];
    K[3] = load_u32_be(key, 3) ^ FK[3];

    for (i = 0; i < SM4_KEY_SCHEDULE; i = i + 4) {
        K[0] ^= SM4_key_sub(K[1] ^ K[2] ^ K[3] ^ CK[i]);
        K[1] ^= SM4_key_sub(K[2] ^ K[3] ^ K[0] ^ CK[i + 1]);
        K[2] ^= SM4_key_sub(K[3] ^ K[0] ^ K[1] ^ CK[i + 2]);
        K[3] ^= SM4_key_sub(K[0] ^ K[1] ^ K[2] ^ CK[i + 3]);
        ks->rk[i    ] = K[0];
        ks->rk[i + 1] = K[1];
        ks->rk[i + 2] = K[2];
        ks->rk[i + 3] = K[3];
    }

    return 1;
}

static size_t pad_length_for(size_t len)
{
    // PKCS#7: always 1..16 bytes of padding, so even an empty input yields one block.
    return SM4_BLOCK_SIZE - (len & (SM4_BLOCK_SIZE - 1));
}

static uint8_t *pad_to_sm4_block_size(const QString &plain, size_t *pad_size)
{
    const QByteArray utf8 = plain.toUtf8();
    const size_t len = static_cast<size_t>(utf8.size());
    const size_t pad = pad_length_for(len);
    uint8_t *buf = new uint8_t[len + pad];
    if (len > 0) {
        std::memcpy(buf, utf8.constData(), len);
    }
    std::memset(buf + len, static_cast<uint8_t>(pad), pad);
    *pad_size = len + pad;
    return buf;
}

// PKCS#7 removal with the length checks the old `size - pad_len` lacked: a wrong key
// or a corrupted value gives an arbitrary last byte, and the unsigned subtraction
// then wrapped to a huge size_t and wrote a 0 into random memory.
static bool unpad_to_origin_size(const uint8_t *buf, size_t size, size_t *origin_size)
{
    if (size == 0 || (size % SM4_BLOCK_SIZE) != 0) {
        return false;
    }
    const uint8_t pad_len = buf[size - 1];
    if (pad_len == 0 || pad_len > SM4_BLOCK_SIZE || pad_len > size) {
        return false;
    }
    // P3-7：校验全部 pad_len 个填充字节都等于 pad_len。
    // 只校验末字节时，损坏密文约 6%（1/16）概率末字节恰好落在合法范围被当口令。
    for (size_t i = size - pad_len; i < size; ++i) {
        if (buf[i] != pad_len) {
            return false;
        }
    }
    *origin_size = size - pad_len;
    return true;
}

// Always fills a full 16-byte key: short strings are zero padded, long ones truncated.
// The old version allocated `key_str.length()` bytes (0 for an empty key) and then let
// sm4_set_key read all 16 bytes.
static void key_to_raw(const QString &key_str, uint8_t key[SM4_BLOCK_SIZE])
{
    std::memset(key, 0, SM4_BLOCK_SIZE);
    const int n = static_cast<int>(std::min<qsizetype>(key_str.size(), SM4_BLOCK_SIZE));
    for (int i = 0; i < n; ++i) {
        key[i] = static_cast<uint8_t>(key_str[i].toLatin1());
    }
}

void sm4_encrypt_ecb_block(const uint8_t *in, uint8_t *out, SM4_KEY *key)
{
    uint32_t B0 = load_u32_be(in, 0);
    uint32_t B1 = load_u32_be(in, 1);
    uint32_t B2 = load_u32_be(in, 2);
    uint32_t B3 = load_u32_be(in, 3);

    for (size_t i = 0; i < SM4_KEY_SCHEDULE; i += 4) {
        B0 ^= SM4_T_slow(B1 ^ B2 ^ B3 ^ key->rk[i]);
        B1 ^= SM4_T_slow(B2 ^ B3 ^ B0 ^ key->rk[i + 1]);
        B2 ^= SM4_T_slow(B3 ^ B0 ^ B1 ^ key->rk[i + 2]);
        B3 ^= SM4_T_slow(B0 ^ B1 ^ B2 ^ key->rk[i + 3]);
    }

    store_u32_be(B3, out);
    store_u32_be(B2, out + 4);
    store_u32_be(B1, out + 8);
    store_u32_be(B0, out + 12);
}

void sm4_decrypt_ecb_block(const uint8_t *in, uint8_t *out, SM4_KEY *key)
{
    uint32_t B0 = load_u32_be(in, 0);
    uint32_t B1 = load_u32_be(in, 1);
    uint32_t B2 = load_u32_be(in, 2);
    uint32_t B3 = load_u32_be(in, 3);

    for (int i = SM4_KEY_SCHEDULE - 1; i >= 0; i -= 4) {
        B0 ^= SM4_T_slow(B1 ^ B2 ^ B3 ^ key->rk[i]);
        B1 ^= SM4_T_slow(B2 ^ B3 ^ B0 ^ key->rk[i - 1]);
        B2 ^= SM4_T_slow(B3 ^ B0 ^ B1 ^ key->rk[i - 2]);
        B3 ^= SM4_T_slow(B0 ^ B1 ^ B2 ^ key->rk[i - 3]);
    }

    store_u32_be(B3, out);
    store_u32_be(B2, out + 4);
    store_u32_be(B1, out + 8);
    store_u32_be(B0, out + 12);
}

const QString sm4_encrypt_ecb(const QString &plain, const QString &key_str)
{
    size_t pad_size = 0;
    uint8_t *buf = pad_to_sm4_block_size(plain, &pad_size);
    uint8_t raw_key[SM4_BLOCK_SIZE];
    key_to_raw(key_str, raw_key);
    SM4_KEY key;
    sm4_set_key(raw_key, &key);

    QByteArray out(static_cast<int>(pad_size), Qt::Uninitialized);
    for (size_t round = 0; round < pad_size; round += SM4_BLOCK_SIZE) {
        sm4_encrypt_ecb_block(buf + round,
                              reinterpret_cast<uint8_t *>(out.data()) + round, &key);
    }
    delete [] buf;

    char *encoded = encode_base64(reinterpret_cast<const uint8_t *>(out.constData()), pad_size);
    const QString result = QString::fromLatin1(encoded);
    delete [] encoded;
    return result;
}

const QString sm4_decrypt_ecb(const QString &crypt, const QString &key_str)
{
    const QByteArray input = crypt.toLatin1();
    size_t olen = 0;
    uint8_t *crypt_text = decode_base64(input.constData(), static_cast<size_t>(input.size()), &olen);
    if (!crypt_text) {
        qDebug() << "sm4: invalid base64 text";
        return QString();
    }
    // A block cipher only accepts whole blocks.  Anything else means the value never
    // was our ciphertext: hand-edited config, a plain-text password, a truncated file.
    if (olen == 0 || (olen % SM4_BLOCK_SIZE) != 0) {
        qDebug() << "sm4: ciphertext length" << olen << "is not a multiple of" << SM4_BLOCK_SIZE;
        delete [] crypt_text;
        return QString();
    }

    uint8_t raw_key[SM4_BLOCK_SIZE];
    key_to_raw(key_str, raw_key);
    SM4_KEY key;
    sm4_set_key(raw_key, &key);

    QByteArray out(static_cast<int>(olen + 1), Qt::Uninitialized);
    uint8_t *out_data = reinterpret_cast<uint8_t *>(out.data());
    for (size_t round = 0; round < olen; round += SM4_BLOCK_SIZE) {
        sm4_decrypt_ecb_block(crypt_text + round, out_data + round, &key);
    }
    delete [] crypt_text;

    size_t origin_size = 0;
    if (!unpad_to_origin_size(out_data, olen, &origin_size)) {
        qDebug() << "sm4: invalid padding, refusing to decode";
        return QString();
    }
    // Encryption writes UTF-8 (same byte stream as `plain.toUtf8()`), so decoding must
    // be UTF-8 as well; the old `QString((const char *)out)` stopped at the first NUL.
    return QString::fromUtf8(reinterpret_cast<const char *>(out_data), static_cast<int>(origin_size));
}

QByteArray sm4_encrypt_ecb_blocks(const QByteArray &plain, const QByteArray &key)
{
    if (key.size() != SM4_BLOCK_SIZE || plain.isEmpty() || (plain.size() % SM4_BLOCK_SIZE) != 0) {
        return QByteArray();
    }
    SM4_KEY schedule;
    sm4_set_key(reinterpret_cast<const uint8_t *>(key.constData()), &schedule);
    QByteArray out(plain.size(), Qt::Uninitialized);
    for (int round = 0; round < plain.size(); round += SM4_BLOCK_SIZE) {
        sm4_encrypt_ecb_block(reinterpret_cast<const uint8_t *>(plain.constData()) + round,
                              reinterpret_cast<uint8_t *>(out.data()) + round, &schedule);
    }
    return out;
}

QByteArray sm4_decrypt_ecb_blocks(const QByteArray &crypt, const QByteArray &key)
{
    if (key.size() != SM4_BLOCK_SIZE || crypt.isEmpty() || (crypt.size() % SM4_BLOCK_SIZE) != 0) {
        return QByteArray();
    }
    SM4_KEY schedule;
    sm4_set_key(reinterpret_cast<const uint8_t *>(key.constData()), &schedule);
    QByteArray out(crypt.size(), Qt::Uninitialized);
    for (int round = 0; round < crypt.size(); round += SM4_BLOCK_SIZE) {
        sm4_decrypt_ecb_block(reinterpret_cast<const uint8_t *>(crypt.constData()) + round,
                              reinterpret_cast<uint8_t *>(out.data()) + round, &schedule);
    }
    return out;
}
