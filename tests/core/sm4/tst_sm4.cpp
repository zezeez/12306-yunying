#include <QtTest>
#include <QByteArray>
#include <QString>

#include <cstring>

#include "lib/sm4/include/sm4.h"
#include "lib/base64/include/base64.h"

class Sm4Test : public QObject
{
    Q_OBJECT

private slots:
    void matchesGbStandardVector();
    void matchesMillionRoundVector();
    void rawApiRejectsBadSizes();
    void stringRoundTrip_data();
    void stringRoundTrip();
    void utf8RoundTrip();
    void shortKeyIsZeroPadded();
    void longKeyIsTruncated();
    void nonBlockCiphertextIsRejected_data();
    void nonBlockCiphertextIsRejected();
    void tamperedPaddingBytesAreRejected();
    void base64RoundTrip_data();
    void base64RoundTrip();
    void base64EncodesShortInputs();
};

namespace {

const char kKey[] = "0123456789abcdeffedcba9876543210";

} // namespace

void Sm4Test::matchesGbStandardVector()
{
    // GB/T 32907-2016, appendix A.1.
    const QByteArray key = QByteArray::fromHex(kKey);
    const QByteArray plain = QByteArray::fromHex(kKey);
    const QByteArray crypt = QByteArray::fromHex("681edf34d206965e86b3e94f536e4246");

    QCOMPARE(sm4_encrypt_ecb_blocks(plain, key), crypt);
    QCOMPARE(sm4_decrypt_ecb_blocks(crypt, key), plain);
}

void Sm4Test::matchesMillionRoundVector()
{
    // GB/T 32907-2016, appendix A.3: one million encryptions of the same block.
    const QByteArray key = QByteArray::fromHex(kKey);
    QByteArray block = key;
    for (int i = 0; i < 1000000; ++i) {
        block = sm4_encrypt_ecb_blocks(block, key);
    }
    QCOMPARE(block.toHex(), QByteArray("595298c7c6fd271f0402f804c33d3f66"));
}

void Sm4Test::rawApiRejectsBadSizes()
{
    const QByteArray key = QByteArray::fromHex(kKey);
    QVERIFY(sm4_encrypt_ecb_blocks(QByteArray(), key).isEmpty());
    QVERIFY(sm4_encrypt_ecb_blocks(QByteArray(15, 'x'), key).isEmpty());
    QVERIFY(sm4_encrypt_ecb_blocks(QByteArray(17, 'x'), key).isEmpty());
    QVERIFY(sm4_encrypt_ecb_blocks(QByteArray(16, 'x'), QByteArray(15, 'k')).isEmpty());
    QVERIFY(sm4_encrypt_ecb_blocks(QByteArray(16, 'x'), QByteArray(17, 'k')).isEmpty());
    QVERIFY(sm4_decrypt_ecb_blocks(QByteArray(), key).isEmpty());
    QVERIFY(sm4_decrypt_ecb_blocks(QByteArray(20, 'x'), key).isEmpty());
}

void Sm4Test::stringRoundTrip_data()
{
    QTest::addColumn<int>("length");
    QTest::newRow("empty") << 0;
    QTest::newRow("one byte") << 1;
    QTest::newRow("fifteen") << 15;
    QTest::newRow("one block") << 16;
    QTest::newRow("one block plus one") << 17;
    QTest::newRow("hundred") << 100;
    QTest::newRow("thousand") << 1000;
}

void Sm4Test::stringRoundTrip()
{
    QFETCH(int, length);
    QString plain;
    plain.reserve(length);
    for (int i = 0; i < length; ++i) {
        plain += QLatin1Char(static_cast<char>('a' + (i % 26)));
    }
    const QString crypt = sm4_encrypt_ecb(plain, "0123456789abcdef");
    QVERIFY(crypt.size() > 0);
    QCOMPARE(sm4_decrypt_ecb(crypt, "0123456789abcdef"), plain);
}

void Sm4Test::utf8RoundTrip()
{
    const QString plain = QStringLiteral("中文口令，测试一下");
    const QString crypt = sm4_encrypt_ecb(plain, "0123456789abcdef");
    QCOMPARE(sm4_decrypt_ecb(crypt, "0123456789abcdef"), plain);
}

void Sm4Test::shortKeyIsZeroPadded()
{
    const QString plain = QStringLiteral("secret");
    for (const QString &key : {QString(), QStringLiteral("abc")}) {
        const QString crypt = sm4_encrypt_ecb(plain, key);
        QCOMPARE(sm4_decrypt_ecb(crypt, key), plain);
    }
}

void Sm4Test::longKeyIsTruncated()
{
    const QString plain = QStringLiteral("secret");
    const QString key = QStringLiteral("0123456789abcdefEXTRA");
    const QString crypt = sm4_encrypt_ecb(plain, key);
    QCOMPARE(sm4_decrypt_ecb(crypt, QStringLiteral("0123456789abcdef")), plain);
}

void Sm4Test::nonBlockCiphertextIsRejected_data()
{
    QTest::addColumn<QString>("cipher");
    // "AAAA" decodes to 3 bytes; "====" to 1 byte; both used to be decrypted as if they
    // were 16-byte blocks.  The 16-byte "1234567890123456" has a padding byte of 0x36.
    QTest::newRow("three bytes") << QStringLiteral("AAAA");
    QTest::newRow("one byte") << QStringLiteral("====");
    QTest::newRow("empty") << QString();
    QTest::newRow("zero padded block") << QStringLiteral("AAAAAAAAAAAAAAAAAAAAAA==");
    QTest::newRow("plain text block") << QStringLiteral("MTIzNDU2Nzg5MDEyMzQ1Ng==");
    QTest::newRow("not base64") << QStringLiteral("123456");
}

void Sm4Test::nonBlockCiphertextIsRejected()
{
    QFETCH(QString, cipher);
    QCOMPARE(sm4_decrypt_ecb(cipher, "0123456789abcdef"), QString());
}

// P3-7：末字节落在 1..16 但前面填充字节被篡改时，旧实现只看末字节，
// 约 6% 的损坏密文会被当成合法口令。这里构造"末字节=2、前一字节!=2"的
// 合法块密文，验证全填充校验会拒绝它。
void Sm4Test::tamperedPaddingBytesAreRejected()
{
    const QByteArray rawKey = QByteArray::fromHex(kKey);
    QByteArray plain(16, 'a');
    plain[14] = char(1);  // pad_len=2 时这里必须是 2，故意改写为 1
    plain[15] = char(2);
    const QByteArray cipherBytes = sm4_encrypt_ecb_blocks(plain, rawKey);
    QVERIFY(!cipherBytes.isEmpty());
    char *encoded = encode_base64(
        reinterpret_cast<const uint8_t *>(cipherBytes.constData()),
        static_cast<size_t>(cipherBytes.size()));
    QVERIFY(encoded != nullptr);
    const QString cipher = QString::fromLatin1(encoded);
    delete [] encoded;
    QCOMPARE(sm4_decrypt_ecb(cipher, QStringLiteral("0123456789abcdef")), QString());
}

void Sm4Test::base64RoundTrip_data()
{
    QTest::addColumn<int>("length");
    QTest::newRow("empty") << 0;
    QTest::newRow("one") << 1;
    QTest::newRow("two") << 2;
    QTest::newRow("three") << 3;
    QTest::newRow("four") << 4;
    QTest::newRow("five") << 5;
    QTest::newRow("sixteen") << 16;
}

void Sm4Test::base64RoundTrip()
{
    QFETCH(int, length);
    QByteArray input(length, Qt::Uninitialized);
    for (int i = 0; i < length; ++i) {
        input[i] = static_cast<char>(i * 7 + 1);
    }
    char *encoded = encode_base64(reinterpret_cast<const uint8_t *>(input.constData()),
                                  static_cast<size_t>(input.size()));
    QVERIFY(encoded != nullptr);
    size_t decodedLen = 0;
    uint8_t *decoded = decode_base64(encoded, std::strlen(encoded), &decodedLen);
    QVERIFY(decoded != nullptr);
    QCOMPARE(QByteArray(reinterpret_cast<const char *>(decoded), static_cast<int>(decodedLen)), input);
    delete [] decoded;
    delete [] encoded;
}

void Sm4Test::base64EncodesShortInputs()
{
    // The old allocation (len << 1) overflowed for these lengths; this pins the output.
    QCOMPARE(QString::fromLatin1(encode_base64(reinterpret_cast<const uint8_t *>("a"), 1)),
             QStringLiteral("YQ=="));
    const QByteArray two = QByteArray("ab");
    QCOMPARE(QString::fromLatin1(encode_base64(reinterpret_cast<const uint8_t *>(two.constData()), 2)),
             QStringLiteral("YWI="));
}

QTEST_APPLESS_MAIN(Sm4Test)

#include "tst_sm4.moc"
