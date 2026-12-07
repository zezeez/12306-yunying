#include <QtTest>

#include "core/update/ed25519.h"

// Ed25519 验证器的正确性门禁。算法自包含实现最容易错在字段约简与点解码，
// 所以直接用 RFC 8032 §7.1 的官方向量固定住行为，再叠加一组篡改用例。
class Ed25519Test : public QObject
{
    Q_OBJECT

private slots:
    void rfc8032Vector1();
    void rfc8032Vector2();
    void rfc8032Vector3();
    void rejectsTamperedMessage();
    void rejectsTamperedSignature();
    void rejectsWrongPublicKey();
    void rejectsBadLengths();
    void rejectsNonCanonicalScalar();
    void manifestMessageCoversDecisionFields();
    void manifestMessageRejectsNewlines();
    void trustedKeyVerifiesRealManifestSignature();
};

namespace {

QByteArray fromHex(const char *hex)
{
    return QByteArray::fromHex(QByteArray(hex));
}

} // namespace

void Ed25519Test::rfc8032Vector1()
{
    // RFC 8032 TEST 1：空消息。
    const QByteArray pk = fromHex(
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const QByteArray sig = fromHex(
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e0652249015"
        "55fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    QVERIFY(core::update::verifyEd25519(QByteArray(), sig, pk));
}

void Ed25519Test::rfc8032Vector2()
{
    // RFC 8032 TEST 2：单字节消息 0x72。
    const QByteArray pk = fromHex(
        "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    const QByteArray msg = fromHex("72");
    const QByteArray sig = fromHex(
        "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
        "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
    QVERIFY(core::update::verifyEd25519(msg, sig, pk));
}

void Ed25519Test::rfc8032Vector3()
{
    // RFC 8032 TEST 3：两字节消息 0xaf82。
    const QByteArray pk = fromHex(
        "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025");
    const QByteArray msg = fromHex("af82");
    const QByteArray sig = fromHex(
        "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
        "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a");
    QVERIFY(core::update::verifyEd25519(msg, sig, pk));
}

void Ed25519Test::rejectsTamperedMessage()
{
    const QByteArray pk = fromHex(
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const QByteArray sig = fromHex(
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e0652249015"
        "55fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    QVERIFY(!core::update::verifyEd25519(QByteArray("x"), sig, pk));
}

void Ed25519Test::rejectsTamperedSignature()
{
    const QByteArray pk = fromHex(
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    QByteArray sig = fromHex(
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e0652249015"
        "55fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    sig[0] = static_cast<char>(sig[0] ^ 0x01);
    QVERIFY(!core::update::verifyEd25519(QByteArray(), sig, pk));

    sig[40] = static_cast<char>(sig[40] ^ 0x01); // 改标量一侧
    QVERIFY(!core::update::verifyEd25519(QByteArray(), sig, pk));
}

void Ed25519Test::rejectsWrongPublicKey()
{
    const QByteArray sig = fromHex(
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e0652249015"
        "55fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    QByteArray pk = fromHex(
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    pk[0] = static_cast<char>(pk[0] ^ 0x01);
    QVERIFY(!core::update::verifyEd25519(QByteArray(), sig, pk));
}

void Ed25519Test::rejectsBadLengths()
{
    const QByteArray sig = fromHex(
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e0652249015"
        "55fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    const QByteArray pk = fromHex(
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    QVERIFY(!core::update::verifyEd25519(QByteArray(), sig.left(63), pk));
    QVERIFY(!core::update::verifyEd25519(QByteArray(), sig, pk.left(31)));
    QVERIFY(!core::update::verifyEd25519(QByteArray(), QByteArray(), QByteArray()));
}

void Ed25519Test::rejectsNonCanonicalScalar()
{
    // S 必须 < L。把 S 填成全 0xff 一定越界，即使其余字节来自真签名。
    const QByteArray pk = fromHex(
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const QByteArray sig = fromHex(
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e0652249015"
        "55fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    QByteArray bad = sig;
    std::memset(bad.data() + 32, 0xff, 32);
    QVERIFY(!core::update::verifyEd25519(QByteArray(), bad, pk));
}

void Ed25519Test::manifestMessageCoversDecisionFields()
{
    const QByteArray msg = core::update::manifestSigningMessage(
        QStringLiteral("0.5.0"),
        QStringLiteral("https://update.your_domain.com/yuny.zip"),
        QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
        QStringLiteral("Windows"));
    const QByteArray expected =
        "version=0.5.0\n"
        "downloadUrl=https://update.your_domain.com/yuny.zip\n"
        "sha256=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\n"
        "platform=Windows";
    QCOMPARE(msg, expected);

    // 任一字段变了，签名的消息就变了——中间人无法只改摘要或只改地址。
    QVERIFY(msg != core::update::manifestSigningMessage(
                       QStringLiteral("0.5.1"),
                       QStringLiteral("https://update.your_domain.com/yuny.zip"),
                       QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
                       QStringLiteral("Windows")));
    QVERIFY(msg != core::update::manifestSigningMessage(
                       QStringLiteral("0.5.0"),
                       QStringLiteral("https://evil.example.com/yuny.zip"),
                       QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
                       QStringLiteral("Windows")));
    QVERIFY(msg != core::update::manifestSigningMessage(
                       QStringLiteral("0.5.0"),
                       QStringLiteral("https://update.your_domain.com/yuny.zip"),
                       QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
                       QStringLiteral("Linux")));
}

void Ed25519Test::manifestMessageRejectsNewlines()
{
    // 换行会让字段边界产生歧义：签名覆盖的必须是无歧义的规范形式。
    QVERIFY(core::update::manifestSigningMessage(
                QStringLiteral("0.5.0\nplatform=Linux"),
                QStringLiteral("https://update.your_domain.com/yuny.zip"),
                QStringLiteral("abc"), QStringLiteral("Windows")).isEmpty());
    QVERIFY(core::update::manifestSigningMessage(
                QStringLiteral("0.5.0"),
                QStringLiteral("https://update.your_domain.com/a\nb"),
                QStringLiteral("abc"), QStringLiteral("Windows")).isEmpty());
}

void Ed25519Test::trustedKeyVerifiesRealManifestSignature()
{
    // 由内置公钥对应的私钥（不进仓库）对上述规范消息签出的真实签名。
    const QByteArray sig = fromHex(
        "588fcabbe21ce4c7c2cae89690cf8b30af925cff307f7ed6b5c2ee5daa7ea3"
        "6f0ac049304d9bfebec8be917503e6ba8b22ca8dced6bdc37f94e99d496e4fea00");
    const QByteArray msg = core::update::manifestSigningMessage(
        QStringLiteral("0.5.0"),
        QStringLiteral("https://update.your_domain.com/yuny.zip"),
        QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
        QStringLiteral("Windows"));
    QCOMPARE(core::update::trustedUpdatePublicKey().size(), 32);
    QVERIFY(core::update::verifyEd25519(msg, sig, core::update::trustedUpdatePublicKey()));

    // 摘要被换掉（攻击者指向自己包的摘要）：签名立刻失效。
    const QByteArray tampered = core::update::manifestSigningMessage(
        QStringLiteral("0.5.0"),
        QStringLiteral("https://update.your_domain.com/yuny.zip"),
        QStringLiteral("0000000000000000000000000000000000000000000000000000000000000000"),
        QStringLiteral("Windows"));
    QVERIFY(!core::update::verifyEd25519(tampered, sig, core::update::trustedUpdatePublicKey()));
}

QTEST_APPLESS_MAIN(Ed25519Test)
#include "tst_ed25519.moc"
