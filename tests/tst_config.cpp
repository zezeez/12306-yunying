#include <QtTest/QtTest>

#include <QSettings>
#include <QSet>
#include <QTemporaryDir>

#include "core/data/appconfig.h"
#include "core/data/config_bindings.h"
#include "core/data/config_keys.h"
#include "core/data/configdata.h"
#include "core/data/config_schema.h"
#include "core/data/config_store.h"
#include "core/data/secret_codec.h"

namespace {

// 单测里没有 app 层的 SecretStore，用一个可逆的假编解码器验证
// "磁盘上必须是密文、模型里必须是明文"这条契约本身。
class TestSecretCodec : public core::SecretCodec
{
public:
    QString protect(const QString &plain) const override
    {
        return QStringLiteral("enc:") + plain;
    }

    QString unprotect(const QString &stored) const override
    {
        if (!stored.startsWith(QStringLiteral("enc:"))) {
            return stored;
        }
        return stored.mid(4);
    }
};

TestSecretCodec g_testSecretCodec;

}

// 配置此前是散落各处的 QSettings 字符串键：拼错不报错、类型靠调用点各自转换。
// 这一组用例守住新约定——所有键在 configFields() 里声明一次，读写都经过 ConfigStore。
class ConfigTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void cleanup();

    void schemaKeysAreUnique();
    void schemaKeysMatchDeclaredConstants();
    void everyFieldHasDefaultOrIsDynamic();
    void storeRoundTripsEachType();
    void nonNumericIntIsIgnored();
    void unknownKeyReadReturnsFallback();
    void unknownKeyWriteIsRefused();
    void storedValueWinsOverDefault();
    void configDataLoadsPersistedValues();
    void receiverAddressRoundTripsThroughConfigData();
    void configDataUsesSchemaDefaults();
    void loaderCoversEverySchemaKey();
    void everySchemaKeyHasABinding();
    void perKeyWriteUpdatesLiveModelButNotSnapshot();
    void saveToStoreRoundTripsThroughLoad();
    void secretFieldsAreEncryptedOnDisk();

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
    core::setSecretCodec(&g_testSecretCodec);
}

void ConfigTest::cleanupTestCase()
{
    core::setSecretCodec(nullptr);
}

void ConfigTest::loaderCoversEverySchemaKey()
{
    // schema 里声明的每个键都必须被 ConfigData::loadFromStore() 读到，
    // 否则就是「键存在、装载漏读」的漂移（历史上 kEmailNotifySenderDomain 就是这样失效的）。
    // 只有界面自己持有、不进 ConfigData 的键例外。
    // 登录三项现在由 ConfigData 持有（UserLoginInfo），只剩已选席别归界面自己管。
    const QSet<QString> uiOwned = {
        QStringLiteral("seat_type/selected_seat_type"),
    };

    QSet<QString> declared;
    for (const core::ConfigField &field : core::configFields()) {
        declared.insert(QString::fromLatin1(field.key));
    }

    core::ConfigStore::takeTrackedKeys();
    core::ConfigStore::setReadTrackingEnabled(true);
    ConfigData data;
    data.loadFromStore();
    const QStringList trackedKeys = core::ConfigStore::takeTrackedKeys();
    core::ConfigStore::setReadTrackingEnabled(false);

    QSet<QString> read;
    for (const QString &key : trackedKeys) {
        read.insert(key);
    }

    QStringList missing;
    for (const QString &key : declared) {
        if (!uiOwned.contains(key) && !read.contains(key)) {
            missing << key;
        }
    }
    missing.sort();
    QVERIFY2(missing.isEmpty(),
             qPrintable(QStringLiteral("loadFromStore() 漏读: ") + missing.join(QStringLiteral(", "))));

    QStringList undeclared;
    for (const QString &key : read) {
        if (!declared.contains(key)) {
            undeclared << key;
        }
    }
    QVERIFY(undeclared.isEmpty());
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
    // 常量是编译期的，运行期拿不到名字表，所以这里必须手写全量清单；关键是双向：
    // 每个常量都要有 schema 条目，schema 里的每个键也都要有对应常量。漏写一个常量
    // 会让数量对不上，把漂移钉死在测试里。
    const QList<QByteArray> declared = {
        core::kCandidateSettingAcceptNewTrain, core::kCandidateSettingAcceptNoSeat, core::kCandidateSettingCandidateTicket, core::kCandidateSettingEndCandidateIndex,
        core::kCandidateSettingExtraDate, core::kCandidateSettingExtraDate2, core::kCandidateSettingExtraDate2En, core::kCandidateSettingExtraDateEn,
        core::kCandidateSettingExtraEndHour, core::kCandidateSettingExtraStartHour, core::kCandidateSettingForceCandidate, core::kCandidateSettingOnlyCandidate,
        core::kCandidateSettingPrioCandidate, core::kEmailNotifyAdvanceMode, core::kEmailNotifyAuthCode,
        core::kEmailNotifyEmailEnableSsl, core::kEmailNotifyEmailNotifyEn, core::kEmailNotifyEmailPort, core::kEmailNotifyEmailServer,
        core::kEmailNotifyKeepAuthCode, core::kEmailNotifyReceiverMailAddress, core::kEmailNotifySenderMailDdress, core::kGrabSettingAcceptNewTrain,
        core::kGrabSettingAutoFrozenTrain, core::kGrabSettingFrozenSeconds, core::kGrabSettingGrabCustom, core::kGrabSettingGrabFixedTime,
        core::kGrabSettingGrabRandom, core::kGrabSettingGrabSeconds, core::kGrabSettingGrabShort, core::kGrabSettingGrabTicketDate,
        core::kGrabSettingGrabTicketTime, core::kGrabSettingIsStudent, core::kGrabSettingNewTrainEndHour, core::kGrabSettingNewTrainStartHour,
        core::kGrabSettingQueryMidStation, core::kLoginKeepPasswd, core::kLoginPasswd, core::kLoginUsername,
        core::kPaySettingActivePay, core::kPaySettingPayMethod, core::kQueryTicketFromStationName, core::kQueryTicketToStationName,
        core::kQueryTicketTourDate, core::kSeatTypePriceHighSeatType, core::kSeatTypePriceLowSeatType, core::kSeatTypePriceLowSufficient,
        core::kSeatTypeSelectedSeatType, core::kSeatTypeStrictSeatType, core::kSeatTypeSufficientSeatType, core::kSettingAutoSyncServerTime,
        core::kSettingDepartureEndHour, core::kSettingDepartureStartHour, core::kSettingCustomMusic,
        core::kSettingCustomMusicPath, core::kSettingMusicIndex, core::kSettingPlayMusic, core::kSettingStopAfterTime,
        core::kSettingTimeServer, core::kTicketPartialSubmit, core::kTrainBeginHour, core::kTrainBeginMinute,
        core::kTrainEndHour, core::kTrainEndMinute, core::kTrainPreferD, core::kTrainPreferG,
        core::kTrainPreferTimeRange, core::kTrainStrictStartTime, core::kTrainStrictTrain, core::kTrainSufficientTicket,
        core::kTrainTravelTimeShort, core::kWxNotifyEnable, core::kWxNotifyKeepSendKey, core::kWxNotifySendKey,
    };
    QCOMPARE(declared.size(), int(core::configFields().size()));
    QSet<QString> declaredKeys;
    for (const QByteArray &key : declared) {
        QVERIFY2(core::findConfigField(QString::fromLatin1(key)) != nullptr, key.constData());
        declaredKeys.insert(QString::fromLatin1(key));
    }
    QCOMPARE(declaredKeys.size(), declared.size());
    for (const core::ConfigField &field : core::configFields()) {
        QVERIFY2(declaredKeys.contains(QString::fromLatin1(field.key)), field.key);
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

void ConfigTest::nonNumericIntIsIgnored()
{
    // 坏配置不能被吞成 0：写入 "abc" 应当被拒绝，读取回退到默认值。
    core::ConfigStore store;
    store.setValue(core::kGrabSettingFrozenSeconds, QStringLiteral("abc"));
    store.sync();
    QVERIFY(!store.contains(core::kGrabSettingFrozenSeconds));
    QCOMPARE(store.value(core::kGrabSettingFrozenSeconds).toInt(), 120);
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

void ConfigTest::configDataLoadsPersistedValues()
{
    // 启动时 ConfigData 必须从配置装载，否则界面没打开过设置页时全是未初始化值。
    core::ConfigStore store;
    store.setValue(core::kGrabSettingFrozenSeconds, 300);
    store.setValue(core::kGrabSettingGrabRandom, true);
    store.setValue(core::kGrabSettingGrabShort, false);
    store.setValue(core::kTicketPartialSubmit, false);
    store.setValue(core::kCandidateSettingEndCandidateIndex, 2);
    store.setValue(core::kEmailNotifyEmailPort, 587);
    store.setValue(core::kEmailNotifyReceiverMailAddress, QStringLiteral("a@example.com, b@example.com"));
    store.sync();

    ConfigData data;
    data.loadFromStore();

    QCOMPARE(data.grabSetting.frozenSeconds, 300);
    QCOMPARE(data.grabSetting.grabMode, ERANDOM);
    QCOMPARE(data.grabSetting.ticketSetting.partialSubmit, false);
    QCOMPARE(data.candidateSetting.selectedEndCandidateMinutes, 120);
    QCOMPARE(data.notifySetting.emailNotify.emailPort, static_cast<quint16>(587));
    QCOMPARE(data.notifySetting.emailNotify.receiverEmailAddress,
             (QVector<QString>{QStringLiteral("a@example.com"), QStringLiteral("b@example.com")}));
}

// email_notify/receiver_mail_address 在 schema 里曾经声明为 String，而界面写的是
// QStringList：coerceToFieldType() 的 String 分支只接受可转成 QString 的值，列表
// 会被整条拒绝（"cannot be converted ... -ignored"），重启后收件人配置丢失；本次
// 会话里因为 ConfigData 内存里还留着 vector，测试发送看起来还是好的。
void ConfigTest::receiverAddressRoundTripsThroughConfigData()
{
    core::ConfigStore store;
    store.setValue(core::kEmailNotifyReceiverMailAddress,
                   QStringList{QStringLiteral("a@x.com"), QStringLiteral("b@y.com")});
    store.sync();
    QCOMPARE(store.value(core::kEmailNotifyReceiverMailAddress).toStringList(),
             (QStringList{QStringLiteral("a@x.com"), QStringLiteral("b@y.com")}));

    ConfigData data;
    data.loadFromStore();
    QCOMPARE(data.notifySetting.emailNotify.receiverEmailAddress,
             (QVector<QString>{QStringLiteral("a@x.com"), QStringLiteral("b@y.com")}));

    // 历史格式：逗号分隔的一个字符串也要读得出来，并在下次保存时升级成列表。
    QSettings settings;
    settings.setValue(QString::fromLatin1(core::kEmailNotifyReceiverMailAddress),
                      QStringLiteral("c@x.com, d@y.com"));
    settings.sync();
    QCOMPARE(store.value(core::kEmailNotifyReceiverMailAddress).toStringList(),
             (QStringList{QStringLiteral("c@x.com"), QStringLiteral("d@y.com")}));
    ConfigData legacy;
    legacy.loadFromStore();
    QCOMPARE(legacy.notifySetting.emailNotify.receiverEmailAddress,
             (QVector<QString>{QStringLiteral("c@x.com"), QStringLiteral("d@y.com")}));
}

void ConfigTest::configDataUsesSchemaDefaults()
{
    ConfigData data;
    data.loadFromStore();

    QCOMPARE(data.grabSetting.frozenSeconds, 120);
    QCOMPARE(data.grabSetting.grabMode, ESHORTINTERVAL);
    QCOMPARE(data.grabSetting.ticketSetting.partialSubmit, true);
    QCOMPARE(data.grabSetting.trainPrio.timeRange.beginHour, 8);
    QCOMPARE(data.grabSetting.trainPrio.timeRange.endHour, 12);
    QCOMPARE(data.generalSetting.timeServer, QStringLiteral("ntp1.nim.ac.cn"));
    QCOMPARE(data.candidateSetting.selectedEndCandidateMinutes, 180);
    QCOMPARE(data.notifySetting.emailNotify.emailPort, static_cast<quint16>(465));
    QCOMPARE(data.notifySetting.emailNotify.enableSsl, true);
    QCOMPARE(data.notifySetting.wxNotify.keepSendKey, true);
}


// schema 与绑定表必须覆盖同一组键：这样"schema 加了键、loader 忘了读"在编译后
// 第一次跑测试就暴露，而不是等用户重启发现某个设置没保存。
void ConfigTest::everySchemaKeyHasABinding()
{
    QSet<QString> bound;
    for (const core::ConfigBinding &binding : core::configBindings()) {
        bound.insert(QString::fromLatin1(binding.key));
    }
    QSet<QString> declared;
    for (const core::ConfigField &field : core::configFields()) {
        declared.insert(QString::fromLatin1(field.key));
    }

    QStringList onlyDeclared;
    for (const QString &key : declared) {
        if (!bound.contains(key)) {
            onlyDeclared << key;
        }
    }
    QStringList onlyBound;
    for (const QString &key : bound) {
        if (!declared.contains(key)) {
            onlyBound << key;
        }
    }
    onlyDeclared.sort();
    onlyBound.sort();
    QVERIFY2(onlyDeclared.isEmpty(),
             qPrintable(QStringLiteral("schema 有、绑定表没有: ") + onlyDeclared.join(QStringLiteral(", "))));
    QVERIFY2(onlyBound.isEmpty(),
             qPrintable(QStringLiteral("绑定表有、schema 没有: ") + onlyBound.join(QStringLiteral(", "))));
}

// 写一项配置：活模型立即更新，快照要等去抖提交后才换新。
// 旧实现每次 setValue 都整份重载 + publish，批量改 N 项就是 N 次跨线程通知。
void ConfigTest::perKeyWriteUpdatesLiveModelButNotSnapshot()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const int frozenBefore = appConfig.snapshot()->getGrabTicketSetting().frozenSeconds;

    core::ConfigStore store;
    store.setValue(core::kGrabSettingFrozenSeconds, 777);
    QCOMPARE(appConfig.data().getGrabTicketSetting().frozenSeconds, 777);
    QCOMPARE(appConfig.snapshot()->getGrabTicketSetting().frozenSeconds, frozenBefore);

    appConfig.commitNow();
    QCOMPARE(appConfig.snapshot()->getGrabTicketSetting().frozenSeconds, 777);
}

// 单向"装载"之外还要有反向"保存"：整份模型写盘后再装载，值必须原样回来，
// 派生字段（grabMode、出发时间区间、抓票时刻）也要能往返。
void ConfigTest::saveToStoreRoundTripsThroughLoad()
{
    ConfigData saved;
    saved.grabSetting.frozenSeconds = 314;
    saved.grabSetting.fixedTimeGrab = true;
    saved.grabSetting.grabMode = EFIXEDTIME;
    saved.grabSetting.grabTicketHour = 9;
    saved.grabSetting.grabTicketMinute = 5;
    saved.grabSetting.grabTicketSecond = 7;
    saved.generalSetting.startTimeRange1 = 6;
    saved.generalSetting.startTimeRange2 = 11;
    saved.generalSetting.timeServer = QStringLiteral("ntp.example.org");
    saved.candidateSetting.selectedEndCandidateMinutes = 120;
    saved.notifySetting.emailNotify.receiverEmailAddress =
        QVector<QString>{QStringLiteral("x@y.com"), QStringLiteral("z@y.com")};
    saved.notifySetting.emailNotify.emailPort = 587;
    saved.loginInfo.userName = QStringLiteral("someone");
    saved.loginInfo.keepPasswd = true;
    saved.saveToStore();

    ConfigData loaded;
    loaded.loadFromStore();
    QCOMPARE(loaded.grabSetting.frozenSeconds, 314);
    QCOMPARE(loaded.grabSetting.grabMode, EFIXEDTIME);
    QCOMPARE(loaded.grabSetting.grabTicketHour, 9);
    QCOMPARE(loaded.grabSetting.grabTicketMinute, 5);
    QCOMPARE(loaded.grabSetting.grabTicketSecond, 7);
    QCOMPARE(loaded.generalSetting.startTimeRange1, 6);
    QCOMPARE(loaded.generalSetting.startTimeRange2, 11);
    QCOMPARE(loaded.generalSetting.timeServer, QStringLiteral("ntp.example.org"));
    QCOMPARE(loaded.candidateSetting.selectedEndCandidateMinutes, 120);
    QCOMPARE(loaded.notifySetting.emailNotify.receiverEmailAddress,
             (QVector<QString>{QStringLiteral("x@y.com"), QStringLiteral("z@y.com")}));
    QCOMPARE(loaded.notifySetting.emailNotify.emailPort, static_cast<quint16>(587));
    QCOMPARE(loaded.loginInfo.userName, QStringLiteral("someone"));
    QCOMPARE(loaded.loginInfo.keepPasswd, true);
}

// 秘密字段：磁盘上是密文，模型里是明文。加密只在持久化层做一次。
void ConfigTest::secretFieldsAreEncryptedOnDisk()
{
    core::ConfigStore store;
    store.setValue(core::kLoginPasswd, QStringLiteral("hunter2"));
    store.setValue(core::kEmailNotifyAuthCode, QStringLiteral("auth-code"));

    QSettings raw;
    const QString passwdOnDisk = raw.value(QString::fromLatin1(core::kLoginPasswd)).toString();
    const QString authOnDisk = raw.value(QString::fromLatin1(core::kEmailNotifyAuthCode)).toString();
    QVERIFY(!passwdOnDisk.isEmpty());
    QVERIFY(passwdOnDisk != QStringLiteral("hunter2"));
    QVERIFY(!authOnDisk.isEmpty());
    QVERIFY(authOnDisk != QStringLiteral("auth-code"));

    ConfigData data;
    data.loadFromStore();
    QCOMPARE(data.loginInfo.passwd, QStringLiteral("hunter2"));
    QCOMPARE(data.notifySetting.emailNotify.authCode, QStringLiteral("auth-code"));
}

QTEST_GUILESS_MAIN(ConfigTest)

#include "tst_config.moc"
