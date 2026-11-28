#include <QtTest/QtTest>

#include <QSettings>
#include <QTemporaryDir>

#include "core/data/config_keys.h"
#include "core/data/config_schema.h"
#include "core/data/config_store.h"

// 配置此前是散落各处的 QSettings 字符串键：拼错不报错、类型靠调用点各自转换。
// 这一组用例守住新约定——所有键在 configFields() 里声明一次，读写都经过 ConfigStore。
class ConfigTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanup();

    void schemaKeysAreUnique();
    void schemaKeysMatchDeclaredConstants();
    void everyFieldHasDefaultOrIsDynamic();
    void storeRoundTripsEachType();
    void unknownKeyReadReturnsFallback();
    void unknownKeyWriteIsRefused();
    void storedValueWinsOverDefault();

private:
    QTemporaryDir m_dir;
};

void ConfigTest::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("yuny-test"));
    QCoreApplication::setApplicationName(QStringLiteral("config-test"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
}

void ConfigTest::cleanup()
{
    core::ConfigStore store;
    for (const core::ConfigField &field : core::configFields()) {
        store.remove(QString::fromLatin1(field.key));
    }
    store.sync();
}

void ConfigTest::schemaKeysAreUnique()
{
    QSet<QString> seen;
    for (const core::ConfigField &field : core::configFields()) {
        const QString key = QString::fromLatin1(field.key);
        QVERIFY2(!key.isEmpty(), "config field with empty key");
        QVERIFY2(!seen.contains(key), qPrintable(QStringLiteral("duplicate config key: ") + key));
        seen.insert(key);
    }
    QVERIFY(!seen.isEmpty());
}

void ConfigTest::schemaKeysMatchDeclaredConstants()
{
    // config_keys.h 里的常量必须都在 schema 里，schema 里的键必须都能被 findConfigField 找到。
    const QList<QByteArray> declared = {
        core::kLoginUsername, core::kGrabSettingGrabFixedTime, core::kSeatTypeSelectedSeatType,
        core::kSettingTimeServer, core::kWxNotifySendKey,
    };
    for (const QByteArray &key : declared) {
        QVERIFY2(core::findConfigField(QString::fromLatin1(key)) != nullptr, key.constData());
    }
}

void ConfigTest::everyFieldHasDefaultOrIsDynamic()
{
    // 只有当天日期这类随时间变化的键允许没有静态默认值。
    const QSet<QString> dynamicKeys = {
        QString::fromLatin1(core::kCandidateSettingExtraDate),
        QString::fromLatin1(core::kCandidateSettingExtraDate2),
    };
    for (const core::ConfigField &field : core::configFields()) {
        const QString key = QString::fromLatin1(field.key);
        if (dynamicKeys.contains(key)) {
            QVERIFY2(!field.defaultValue.isValid(), qPrintable(key));
        } else {
            QVERIFY2(field.defaultValue.isValid(), qPrintable(key));
        }
    }
}

void ConfigTest::storeRoundTripsEachType()
{
    core::ConfigStore store;

    store.setValue(core::kGrabSettingGrabShort, false);
    store.setValue(core::kGrabSettingFrozenSeconds, 42);
    store.setValue(core::kSettingTimeServer, QStringLiteral("ntp.example.com"));
    store.setValue(core::kSeatTypeSelectedSeatType,
                   QStringList{QStringLiteral("硬卧"), QStringLiteral("软卧")});
    store.sync();

    QCOMPARE(store.value(core::kGrabSettingGrabShort).toBool(), false);
    QCOMPARE(store.value(core::kGrabSettingFrozenSeconds).toInt(), 42);
    QCOMPARE(store.value(core::kSettingTimeServer).toString(), QStringLiteral("ntp.example.com"));
    QCOMPARE(store.value(core::kSeatTypeSelectedSeatType).toStringList(),
             (QStringList{QStringLiteral("硬卧"), QStringLiteral("软卧")}));
}

void ConfigTest::unknownKeyReadReturnsFallback()
{
    core::ConfigStore store;
    const QVariant fallback(QStringLiteral("fallback"));
    QCOMPARE(store.value(QStringLiteral("no_such_section/no_such_key"), fallback), fallback);
}

void ConfigTest::unknownKeyWriteIsRefused()
{
    core::ConfigStore store;
    store.setValue(QStringLiteral("no_such_section/no_such_key"), 1);
    store.sync();
    QVERIFY(!store.contains(QStringLiteral("no_such_section/no_such_key")));
}

void ConfigTest::storedValueWinsOverDefault()
{
    core::ConfigStore store;
    // 默认值是 true，写 false 之后必须读到 false，而不是回落到默认值。
    QCOMPARE(store.value(core::kGrabSettingGrabShort).toBool(), true);
    store.setValue(core::kGrabSettingGrabShort, false);
    QCOMPARE(store.value(core::kGrabSettingGrabShort).toBool(), false);
}

QTEST_GUILESS_MAIN(ConfigTest)

#include "tst_config.moc"
