#include <QtTest/QtTest>

#include <QDate>
#include <QSettings>
#include <QTemporaryDir>

#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/secret_codec.h"
#include "core/domain/login_credentials.h"
#include "core/domain/query_date.h"
#include "core/domain/smtp_directory.h"
#include "core/domain/time_window.h"

namespace {

// 单测里没有 app 层 SecretStore：用可逆编解码器验证门面写入的是原样密码。
class TestSecretCodec : public core::SecretCodec
{
public:
    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key)
        return Result{plain.isEmpty() ? QString() : QStringLiteral("enc:") + plain,
                      true, QString()};
    }

    Result unprotect(const QString &key, const QString &stored) const override
    {
        Q_UNUSED(key)
        if (!stored.startsWith(QStringLiteral("enc:"))) {
            return Result{stored, true, QString()};
        }
        return Result{stored.mid(4), true, QString()};
    }
};

TestSecretCodec g_testSecretCodec;

} // namespace

class ConfigRulesTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void passwordKeepsLeadingAndTrailingSpaces();
    void userNameIsTrimmedButPasswordIsNot();
    void timeWindowCrossesMidnightWithoutHour24();
    void timeWindowRejectsLegacyHour24();
    void timeWindowMembershipHonoursCrossDay();
    void nextAndPreviousHourWrapAround();
    void smtpMappingCoversKnownAndUnknownDomains();
    void queryDateIsClampedToBookableRange();
    void configServiceWritesRulesThroughSingleEntry();
    void configServiceNormalizesStoredTimeWindow();

private:
    QTemporaryDir m_dir;
};

void ConfigRulesTest::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("yuny-test"));
    QCoreApplication::setApplicationName(QStringLiteral("config-rules-test"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
    core::setSecretCodec(&g_testSecretCodec);
}

void ConfigRulesTest::cleanupTestCase()
{
    core::setSecretCodec(nullptr);
}

void ConfigRulesTest::passwordKeepsLeadingAndTrailingSpaces()
{
    const core::LoginCredentials credentials =
        core::LoginCredentials::fromRawInput(QStringLiteral("someone"),
                                             QStringLiteral("  secret with spaces  "));
    QCOMPARE(credentials.password, QStringLiteral("  secret with spaces  "));
    QVERIFY(credentials.isValid());
}

void ConfigRulesTest::userNameIsTrimmedButPasswordIsNot()
{
    const core::LoginCredentials credentials =
        core::LoginCredentials::fromRawInput(QStringLiteral("  someone@example.com  "),
                                             QStringLiteral(" abcd12 "));
    QCOMPARE(credentials.userName, QStringLiteral("someone@example.com"));
    QCOMPARE(credentials.password, QStringLiteral(" abcd12 "));
}

void ConfigRulesTest::timeWindowCrossesMidnightWithoutHour24()
{
    const core::TimeWindow window = core::normalizeTimeWindow(23, 30, 1, 15);
    QVERIFY(window.crossesMidnight);
    QCOMPARE(window.beginHour, 23);
    QCOMPARE(window.endHour, 1);
    QVERIFY(core::beginTimeOf(window).isValid());
    QVERIFY(core::endTimeOf(window).isValid());
    QCOMPARE(core::endTimeOf(window), QTime(1, 15));
}

void ConfigRulesTest::timeWindowRejectsLegacyHour24()
{
    // 失效场景：把 23 点的终点写成 24 点，QTime(24, x) 无效；读回时必须夹回 23。
    const core::TimeWindow window = core::normalizeTimeWindow(23, 0, 24, 0);
    QCOMPARE(window.endHour, 23);
    QVERIFY(core::endTimeOf(window).isValid());
}

void ConfigRulesTest::timeWindowMembershipHonoursCrossDay()
{
    const core::TimeWindow window = core::normalizeTimeWindow(22, 0, 1, 0);
    QVERIFY(core::timeInWindow(window, 22, 0));
    QVERIFY(core::timeInWindow(window, 23, 30));
    QVERIFY(core::timeInWindow(window, 0, 30));
    QVERIFY(core::timeInWindow(window, 1, 0));
    QVERIFY(!core::timeInWindow(window, 1, 1));
    QVERIFY(!core::timeInWindow(window, 21, 59));
}

void ConfigRulesTest::nextAndPreviousHourWrapAround()
{
    QCOMPARE(core::nextHour(23), 0);
    QCOMPARE(core::previousHour(0), 23);
    QCOMPARE(core::nextHour(8), 9);
    QCOMPARE(core::previousHour(8), 7);
}

void ConfigRulesTest::smtpMappingCoversKnownAndUnknownDomains()
{
    QCOMPARE(core::smtpServerForDomain(QStringLiteral("@163.com")),
             QStringLiteral("smtp.163.com"));
    QCOMPARE(core::smtpServerForDomain(QStringLiteral("@yahoo.com")),
             QStringLiteral("smtp.mail.yahoo.com"));
    QCOMPARE(core::smtpServerForDomain(QStringLiteral("@QQ.COM")),
             QStringLiteral("smtp.qq.com"));
    QCOMPARE(core::smtpServerForDomain(QStringLiteral("@example.org")),
             QStringLiteral("smtp.example.org"));
    QVERIFY(core::smtpServerForDomain(QString()).isEmpty());
}

void ConfigRulesTest::queryDateIsClampedToBookableRange()
{
    const QDate today(2026, 12, 7);
    QCOMPARE(core::normalizeQueryDate(QString(), today), QStringLiteral("2026-12-07"));
    QCOMPARE(core::normalizeQueryDate(QStringLiteral("garbage"), today),
             QStringLiteral("2026-12-07"));
    QCOMPARE(core::normalizeQueryDate(QStringLiteral("2026-12-01"), today),
             QStringLiteral("2026-12-07"));
    QCOMPARE(core::normalizeQueryDate(QStringLiteral("2026-12-21"), today),
             QStringLiteral("2026-12-21"));
    QCOMPARE(core::normalizeQueryDate(QStringLiteral("2027-01-01"), today),
             QStringLiteral("2026-12-21"));
}

void ConfigRulesTest::configServiceWritesRulesThroughSingleEntry()
{
    core::ConfigService service;
    const core::LoginCredentials credentials =
        core::LoginCredentials::fromRawInput(QStringLiteral("  someone  "),
                                             QStringLiteral(" pass word "));
    service.setCredentials(credentials);
    QCOMPARE(service.credentials().userName, QStringLiteral("someone"));
    QCOMPARE(service.credentials().password, QStringLiteral(" pass word "));

    service.setSmtpServerForDomain(QStringLiteral("@yahoo.com"));
    QCOMPARE(service.value(QString::fromLatin1(core::kEmailNotifyEmailServer)).toString(),
             QStringLiteral("smtp.mail.yahoo.com"));

    service.setQueryDate(QStringLiteral("2026-12-08"));
    QCOMPARE(service.normalizedQueryDate(QDate(2026, 12, 7)), QStringLiteral("2026-12-08"));
}

void ConfigRulesTest::configServiceNormalizesStoredTimeWindow()
{
    core::ConfigService service;
    service.setValue(QString::fromLatin1(core::kTrainBeginHour), 23);
    service.setValue(QString::fromLatin1(core::kTrainBeginMinute), 0);
    service.setValue(QString::fromLatin1(core::kTrainEndHour), 24);
    service.setValue(QString::fromLatin1(core::kTrainEndMinute), 0);

    const core::TimeWindow restored = service.trainTimeWindow();
    QCOMPARE(restored.endHour, 23);
    QVERIFY(core::endTimeOf(restored).isValid());

    service.setTrainTimeWindow(core::normalizeTimeWindow(23, 0, 1, 0));
    QCOMPARE(service.value(QString::fromLatin1(core::kTrainEndHour)).toInt(), 1);
    QVERIFY(service.trainTimeWindow().crossesMidnight);
}

QTEST_GUILESS_MAIN(ConfigRulesTest)

#include "tst_config_rules.moc"
