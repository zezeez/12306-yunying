#include <QtTest>

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>

#include "core/update/update_manifest.h"

// 更新清单的校验规则。
//
// 背景：更新清单走的是未加密的通道，下载地址与摘要都在同一条响应里。
// 客户端如果不自己把关，在途攻击者可以同时替换地址与摘要，摘要自证、
// 更新包来自任意站点、用户一点确认就执行了陌生二进制。
// 这里守住客户端能守的那几条：主机白名单、加密传输、摘要必须存在且合法。
class UpdateManifestTest : public QObject
{
    Q_OBJECT

private slots:
    void acceptsHttpsHostOnAllowList();
    void rejectsHostOutsideAllowList();
    void rejectsPlainTransportUnlessHostIsInsecureList();
    void rejectsMissingDigest();
    void rejectsMalformedDigest();
    void digestMatchesIgnoringCase();
    void digestRejectsWrongContent();
    void versionCompareIsNumeric();
    void newerVersionRejectsDowngrade();
    void fileDigestMatchesStreamedContent();
    void fileDigestRejectsWrongContent();
    void fileDigestRejectsMissingFile();
};

namespace {

const QString &goodDigest()
{
    static const QString digest = QStringLiteral(
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    return digest;
}

QStringList allowedHosts()
{
    return {QStringLiteral("101.201.78.185")};
}

QStringList insecureHosts()
{
    return {QStringLiteral("101.201.78.185")};
}

} // namespace

void UpdateManifestTest::acceptsHttpsHostOnAllowList()
{
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("https://101.201.78.185/yuny.zip"),
                                                goodDigest(), allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::Ok);
    // 主机名大小写不敏感。
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("https://101.201.78.185/yuny.zip"),
                                                goodDigest().toUpper(), allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::Ok);
}

void UpdateManifestTest::rejectsHostOutsideAllowList()
{
    // 清单可以随便把更新包指向别的站点——这正是要堵的口子。
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("https://evil.example.com/yuny.zip"),
                                                goodDigest(), allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::UntrustedHost);
}

void UpdateManifestTest::rejectsPlainTransportUnlessHostIsInsecureList()
{
    // 名单外的主机即使在名单里的"允许明文"列表也没有豁免。
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("http://evil.example.com/yuny.zip"),
                                                goodDigest(), allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::UntrustedHost);
    // 名单内但不在明文白名单里的主机：拒绝明文。
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("http://101.201.78.185/yuny.zip"),
                                                goodDigest(), allowedHosts(), QStringList()),
             core::update::ManifestVerdict::InsecureTransport);
    // 更新服务自己还没上 HTTPS，它在明文白名单里。
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("http://101.201.78.185/yuny.zip"),
                                                goodDigest(), allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::Ok);
}

void UpdateManifestTest::rejectsMissingDigest()
{
    // 没有摘要就装，等于没校验：直接拒绝，不再"警告后放行"。
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("https://101.201.78.185/yuny.zip"),
                                                QString(), allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::MissingDigest);
}

void UpdateManifestTest::rejectsMalformedDigest()
{
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("https://101.201.78.185/yuny.zip"),
                                                QStringLiteral("abc123"), allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::MalformedDigest);
    QCOMPARE(core::update::checkUpdateManifest(QStringLiteral("https://101.201.78.185/yuny.zip"),
                                                QStringLiteral("z") + goodDigest().left(63),
                                                allowedHosts(), insecureHosts()),
             core::update::ManifestVerdict::MalformedDigest);
}

void UpdateManifestTest::digestMatchesIgnoringCase()
{
    const QByteArray content("hello update package");
    const QString digest = QString::fromLatin1(
        QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex());
    QVERIFY(core::update::digestMatches(digest, content));
    QVERIFY(core::update::digestMatches(digest.toUpper(), content));
}

void UpdateManifestTest::digestRejectsWrongContent()
{
    const QByteArray content("hello update package");
    const QString digest = QString::fromLatin1(
        QCryptographicHash::hash(QByteArray("other"), QCryptographicHash::Sha256).toHex());
    QVERIFY(!core::update::digestMatches(digest, content));
    // 格式不合法的摘要一律判不匹配，不能当成"没有摘要就跳过"。
    QVERIFY(!core::update::digestMatches(QStringLiteral("abc123"), content));
}

void UpdateManifestTest::versionCompareIsNumeric()
{
    QVERIFY(core::update::compareVersions(QStringLiteral("0.4.1"), QStringLiteral("0.4.0")) > 0);
    QVERIFY(core::update::compareVersions(QStringLiteral("0.10.0"), QStringLiteral("0.9.0")) > 0);
    QVERIFY(core::update::compareVersions(QStringLiteral("1.0"), QStringLiteral("1.0.0")) == 0);
    QVERIFY(core::update::compareVersions(QStringLiteral("0.3.9"), QStringLiteral("0.4.0")) < 0);
}

void UpdateManifestTest::newerVersionRejectsDowngrade()
{
    QVERIFY(core::update::isNewerVersion(QStringLiteral("0.4.1"), QStringLiteral("0.4.0")));
    QVERIFY(!core::update::isNewerVersion(QStringLiteral("0.4.0"), QStringLiteral("0.4.0")));
    QVERIFY(!core::update::isNewerVersion(QStringLiteral("0.3.0"), QStringLiteral("0.4.0")));
}

// 摘要要对**落盘的文件**算：更新包上百 MB，readAll 进内存再算会让峰值翻倍。
// 这里确认流式算出来的结果与一次性算出来的一致，且文件不同就判不匹配。
void UpdateManifestTest::fileDigestMatchesStreamedContent()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("package.bin"));

    QByteArray content;
    content.reserve(300000);
    for (int i = 0; i < 3000; ++i) {
        content.append(QByteArray(100, static_cast<char>('a' + (i % 26))));
    }

    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
    file.close();

    const QString digest = QString::fromLatin1(
        QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex());
    QVERIFY(core::update::digestMatchesFile(digest, path));
    // 大小写不敏感。
    QVERIFY(core::update::digestMatchesFile(digest.toUpper(), path));
}

void UpdateManifestTest::fileDigestRejectsWrongContent()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("package.bin"));

    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray("tampered"));
    file.close();

    const QString digest = QString::fromLatin1(
        QCryptographicHash::hash(QByteArray("original"), QCryptographicHash::Sha256).toHex());
    QVERIFY(!core::update::digestMatchesFile(digest, path));
    // 摘要格式不合法一律判不匹配。
    QVERIFY(!core::update::digestMatchesFile(QStringLiteral("not-a-digest"), path));
}

void UpdateManifestTest::fileDigestRejectsMissingFile()
{
    QVERIFY(!core::update::digestMatchesFile(
        QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
        QStringLiteral("/nonexistent/path/package.bin")));
}

QTEST_APPLESS_MAIN(UpdateManifestTest)

#include "tst_update_manifest.moc"
