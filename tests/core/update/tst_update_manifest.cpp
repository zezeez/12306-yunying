#include <QtTest>

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>

#include "core/update/update_manifest.h"

// 更新清单的校验规则。
//
// 背景：地址与摘要都来自同一条清单，摘要只能证明"包和清单说的一致"，
// 不能证明"清单本身可信"。因此这里只守最后一道静态规则：主机固定为
// 内置域名、必须 https、摘要必须存在且合法。清单的可信性由
// UpdateInfo::parse 的 Ed25519 验签负责（见 tst_protocol / tst_ed25519）。
class UpdateManifestTest : public QObject
{
    Q_OBJECT

private slots:
    void acceptsHttpsUpdateHost();
    void rejectsHostOutsideUpdateDomain();
    void rejectsPlainTransportAlways();
    void rejectsIpAddressAsDownloadHost();
    void rejectsMissingDigest();
    void rejectsMalformedDigest();
    void digestMatchesIgnoringCase();
    void digestRejectsWrongContent();
    void versionCompareIsNumeric();
    void versionCompareKeepsRcSemantics();
    void newerVersionRejectsDowngrade();
    void versionStringValidation();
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

const QString &goodUrl()
{
    static const QString url = QStringLiteral("https://update.your_domain.com/yuny.zip");
    return url;
}

} // namespace

void UpdateManifestTest::acceptsHttpsUpdateHost()
{
    QCOMPARE(core::update::checkUpdateManifest(goodUrl(), goodDigest()),
             core::update::ManifestVerdict::Ok);
    // 主机名大小写不敏感，摘要大小写也不敏感。
    QCOMPARE(core::update::checkUpdateManifest(
                 QStringLiteral("https://UPDATE.YOUR_DOMAIN.COM/yuny.zip"),
                 goodDigest().toUpper()),
             core::update::ManifestVerdict::Ok);
}

void UpdateManifestTest::rejectsHostOutsideUpdateDomain()
{
    // 清单可以随便把更新包指向别的站点——这正是要堵的口子。
    QCOMPARE(core::update::checkUpdateManifest(
                 QStringLiteral("https://evil.example.com/yuny.zip"), goodDigest()),
             core::update::ManifestVerdict::UntrustedHost);
    // 子域名也不行：必须是内置域名本身。
    QCOMPARE(core::update::checkUpdateManifest(
                 QStringLiteral("https://evil.update.your_domain.com/yuny.zip"), goodDigest()),
             core::update::ManifestVerdict::UntrustedHost);
}

void UpdateManifestTest::rejectsPlainTransportAlways()
{
    // 明文一律拒绝，不再有"允许明文"的主机例外。
    QCOMPARE(core::update::checkUpdateManifest(
                 QStringLiteral("http://update.your_domain.com/yuny.zip"), goodDigest()),
             core::update::ManifestVerdict::InsecureTransport);
    // 主机不在名单内时先判主机，同样是拒绝。
    QCOMPARE(core::update::checkUpdateManifest(
                 QStringLiteral("http://evil.example.com/yuny.zip"), goodDigest()),
             core::update::ManifestVerdict::UntrustedHost);
}

void UpdateManifestTest::rejectsIpAddressAsDownloadHost()
{
    // 旧的 101.201.78.185 白名单已移除：IP 主机不再被接受。
    QCOMPARE(core::update::checkUpdateManifest(
                 QStringLiteral("https://101.201.78.185/yuny.zip"), goodDigest()),
             core::update::ManifestVerdict::UntrustedHost);
    QCOMPARE(core::update::checkUpdateManifest(
                 QStringLiteral("http://101.201.78.185/yuny.zip"), goodDigest()),
             core::update::ManifestVerdict::UntrustedHost);
}

void UpdateManifestTest::rejectsMissingDigest()
{
    // 没有摘要就装，等于没校验：直接拒绝，不再"警告后放行"。
    QCOMPARE(core::update::checkUpdateManifest(goodUrl(), QString()),
             core::update::ManifestVerdict::MissingDigest);
}

void UpdateManifestTest::rejectsMalformedDigest()
{
    QCOMPARE(core::update::checkUpdateManifest(goodUrl(), QStringLiteral("abc123")),
             core::update::ManifestVerdict::MalformedDigest);
    QCOMPARE(core::update::checkUpdateManifest(
                 goodUrl(), QStringLiteral("z") + goodDigest().left(63)),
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

// 正式版必须大于同号 RC；RC 序号按数字比较而不是字符串（rc10 > rc9）。
// 失效场景：把 "-rcN" 当主版本段的后缀直接取数字前缀，三者全判相等。
void UpdateManifestTest::versionCompareKeepsRcSemantics()
{
    QVERIFY(core::update::compareVersions(QStringLiteral("0.4.0"),
                                          QStringLiteral("0.4.0-rc9")) > 0);
    QVERIFY(core::update::compareVersions(QStringLiteral("0.4.0-rc9"),
                                          QStringLiteral("0.4.0")) < 0);
    QVERIFY(core::update::compareVersions(QStringLiteral("0.4.0-rc10"),
                                          QStringLiteral("0.4.0-rc9")) > 0);
    QVERIFY(core::update::compareVersions(QStringLiteral("0.4.0-rc2"),
                                          QStringLiteral("0.4.0-rc10")) < 0);
    QVERIFY(core::update::compareVersions(QStringLiteral("0.4.0-rc1"),
                                          QStringLiteral("0.4.0-rc1")) == 0);
    // 超长 rc 序号不能溢出成"更新"。
    QVERIFY(core::update::compareVersions(
                QStringLiteral("0.4.0-rc999999999999999999999999"),
                QStringLiteral("0.4.0")) < 0);
    QVERIFY(core::update::isNewerVersion(QStringLiteral("0.4.0"),
                                         QStringLiteral("0.4.0-rc9")));
    QVERIFY(!core::update::isNewerVersion(QStringLiteral("0.4.0-rc9"),
                                          QStringLiteral("0.4.0")));
}

void UpdateManifestTest::newerVersionRejectsDowngrade()
{
    QVERIFY(core::update::isNewerVersion(QStringLiteral("0.4.1"), QStringLiteral("0.4.0")));
    QVERIFY(!core::update::isNewerVersion(QStringLiteral("0.4.0"), QStringLiteral("0.4.0")));
    QVERIFY(!core::update::isNewerVersion(QStringLiteral("0.3.0"), QStringLiteral("0.4.0")));
}

// 版本号会拼进路径：格式必须是 ASCII 数字点分，可选 -rcN。
// 任何分隔符、空段、绝对路径、空白与非 ASCII 字符都不能放过。
void UpdateManifestTest::versionStringValidation()
{
    const QStringList valid{
        QStringLiteral("0.4.0"), QStringLiteral("6.12.2"), QStringLiteral("1"),
        QStringLiteral("1.2.3-rc4"), QStringLiteral("10.20.30")
    };
    for (const QString &v : valid) {
        QVERIFY2(core::update::isValidVersionString(v), qPrintable(v));
    }

    const QStringList invalid{
        QString(), QStringLiteral("."), QStringLiteral(".."),
        QStringLiteral("1..2"), QStringLiteral("1.2."), QStringLiteral(".1.2"),
        QStringLiteral("x/../../evil"), QStringLiteral("x\\..\\evil"),
        QStringLiteral("/abs/path"), QStringLiteral("C:/abs/path"),
        QStringLiteral("1.2.3/"), QStringLiteral("1.2.3 rc1"),
        QStringLiteral("1.2.3-rc"), QStringLiteral("1.2.3-rcx"),
        QStringLiteral("1.2.3-rc1-rc2"), QStringLiteral("１.２.３")
    };
    for (const QString &v : invalid) {
        QVERIFY2(!core::update::isValidVersionString(v), qPrintable(v));
    }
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
