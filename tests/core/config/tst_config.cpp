#include <QtTest/QtTest>

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>

#include <type_traits>
#include <utility>

#include "core/config/appconfig.h"
#include "core/config/config_bindings.h"
#include "core/config/config_keys.h"
#include "core/config/configdata.h"
#include "core/config/config_schema.h"
#include "core/config/config_service.h"
#include "core/config/config_store.h"
#include "core/config/secret_codec.h"
#include "core/domain/silent_car.h"

namespace {

// 单测里没有 app 层的 SecretStore，用一个可逆的假编解码器验证
// "磁盘上必须是密文、模型里必须是明文"这条契约本身。
class TestSecretCodec : public core::SecretCodec
{
public:
    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key)
        // 与真实 SecretStore 对齐：空明文不产生密文，避免 decode() 把
        // "enc:"（非空输入解出空串）误判成解密失败。
        if (plain.isEmpty()) {
            return Result{QString(), true, QString()};
        }
        return Result{QStringLiteral("enc:") + plain, true, QString()};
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

// 秘密字段的通用用例需要"记住密码"开着：写入口现在按这个开关决定
// 登录凭据是否落盘（见 ConfigStore::setValue），这里显式声明前置条件。
void rememberCredentials()
{
    core::ConfigStore store;
    store.setValue(core::kLoginKeepPasswd, true);
}

// 解密失败的实现：磁盘上有密文却解不出明文（换机器/DPAPI 损坏/数据损坏）。
// 用来验证 value() 在解不开时显式报错并回落默认值，而不是把密文或乱码交给调用方。
class FailingSecretCodec : public core::SecretCodec
{
public:
    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key)
        return Result{QStringLiteral("enc:") + plain, true, QString()};
    }
    Result unprotect(const QString &key, const QString &stored) const override
    {
        Q_UNUSED(key)
        Q_UNUSED(stored)
        return Result{QString(), false, QStringLiteral("cannot decrypt")};
    }
};

FailingSecretCodec g_failingSecretCodec;

// 没有可用保管后端的实现：protect 一律失败。
// 用来验证"没有后端就不落盘"——绝不把明文或伪密文写进配置文件。
class NoBackendSecretCodec : public core::SecretCodec
{
public:
    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key)
        Q_UNUSED(plain)
        return Result{QString(), false, QStringLiteral("no backend")};
    }
    Result unprotect(const QString &key, const QString &stored) const override
    {
        Q_UNUSED(key)
        return Result{stored, true, QString()};
    }
};

NoBackendSecretCodec g_noBackendSecretCodec;

// 复现的嵌套写入：protect() 在 saveToStore 的循环里被调用，
// 此刻 commitNow 持有 ConfigWriteGuard 且 m_committing=true。codec 借这个时机
// 经另一个 ConfigStore 写入普通键，模拟"嵌套 GUI 事件循环里用户又改了配置"。
// 只写一次，避免 saveToStore 遍历多个秘密键时重复触发。
class NestedWriteSecretCodec : public core::SecretCodec
{
public:
    mutable bool fired = false;

    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key);
        if (!fired && !plain.isEmpty()) {
            fired = true;
            core::ConfigStore store;
            store.setValue(core::kGrabSettingFrozenSeconds, 999);
        }
        return Result{QStringLiteral("enc:") + plain, true, QString()};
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

NestedWriteSecretCodec g_nestedWriteSecretCodec;

// spy 后端，只统计 protect() 调用次数。未勾选"记住密码"时写秘密键
// 必须完全不触碰凭据后端（macOS/Linux 上 protect 会 fork 钥匙串进程写明文）。
class CountingSecretCodec : public core::SecretCodec
{
public:
    mutable int protectCalls = 0;

    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key)
        ++protectCalls;
        return Result{QStringLiteral("enc:") + plain, true, QString()};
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

CountingSecretCodec g_countingSecretCodec;

// remove() 在 codec->remove() 的嵌套循环里被用户重新输入同键打断时，
// 删除必须按"最后意图"作废；同时 remove 后缓存必须失效，重存同一明文要重新 protect。
class RemoveRewriteSecretCodec : public core::SecretCodec
{
public:
    mutable int protectCalls = 0;
    mutable int removeCalls = 0;
    QString rewriteKey;
    QString rewritePlain;
    bool rewriteOnce = false;
    mutable bool rewritten = false;

    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key)
        ++protectCalls;
        return Result{QStringLiteral("enc:") + plain, true, QString()};
    }
    Result unprotect(const QString &key, const QString &stored) const override
    {
        Q_UNUSED(key)
        if (!stored.startsWith(QStringLiteral("enc:"))) {
            return Result{stored, true, QString()};
        }
        return Result{stored.mid(4), true, QString()};
    }
    bool remove(const QString &key) const override
    {
        Q_UNUSED(key)
        ++removeCalls;
        if (rewriteOnce && !rewritten) {
            rewritten = true;
            core::ConfigStore nested;
            nested.setValue(rewriteKey, rewritePlain);
        }
        return true;
    }
};

RemoveRewriteSecretCodec g_removeRewriteCodec;

// 在 protect() 里一次性经另一个 ConfigStore 重入写同键的新明文，
// 模拟钥匙串嵌套事件循环里用户继续输入。外层 setValue 持有旧 coerced，
// 若返回后用旧值回写模型/磁盘，逐字输入就会被截断成首字符。
class NestedInputSecretCodec : public core::SecretCodec
{
public:
    mutable bool fired = false;
    QString nestedKey;
    QString nestedValue;

    Result protect(const QString &key, const QString &plain) const override
    {
        Q_UNUSED(key)
        if (!fired && !plain.isEmpty()) {
            fired = true;
            core::ConfigStore nested;
            nested.setValue(nestedKey, nestedValue);
        }
        return Result{QStringLiteral("enc:") + plain, true, QString()};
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

NestedInputSecretCodec g_nestedInputSecretCodec;

// 临时替换 codec，作用域结束自动恢复——即使断言失败提前返回也不会污染后续用例。
struct ScopedCodec {
    explicit ScopedCodec(const core::SecretCodec *next) : previous(core::secretCodec())
    {
        core::setSecretCodec(next);
    }
    ~ScopedCodec() { core::setSecretCodec(previous); }
    const core::SecretCodec *previous;
};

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
    void storedBoolStringKeepsMeaning();
    void boolStringAcceptsCommonSpelling();
    void nonBooleanStringIsRejected();
    void boolStringWriteIsCoercedBeforePersist();
    void unknownKeyReadReturnsFallback();
    void unknownKeyWriteIsRefused();
    void storedValueWinsOverDefault();
    void configDataLoadsPersistedValues();
    void receiverAddressRoundTripsThroughConfigData();
    void configDataUsesSchemaDefaults();
    void loaderCoversEverySchemaKey();
    void everySchemaKeyHasABinding();
    void perKeyWriteUpdatesLiveModelButNotSnapshot();
    void setValueIsVisibleOnDiskImmediately();
    void ensureFreshReusesSnapshotWhenUnchanged();
    void ensureFreshRefreshesAfterLiveModelWrites();
    void saveToStoreRoundTripsThroughLoad();
    void secretKeepFlagsGatePersistence();
    void secretFieldsAreEncryptedOnDisk();
    void secretReadBackEqualsPlaintext();
    void failedSecretDecodeReportsExplicitError();
    void undecodableSecretCiphertextSurvivesFullCommit();
    void secretIsNotPersistedWithoutBackend();
    void grabModeMigrationAndSingleTruth();
    void writeGuardPrefersLiveModel();
    void writeGuardDoesNotWriteDisk();
    void nestedWriteDuringCommitIsPersistedByPendingCommit();
    void writeGuardReportsUiOwnedWrite();
    void writeGuardReportsSuppressedRemove();
    void nonGuiThreadWriteIsRefused();
    void nonGuiReadDuringWriteSuspendDoesNotAbort();
    void writeSuspendIsVisibleAcrossThreads();
    void bindingGetSetRoundTrips();
    void defaultsAreNormalizedToGetterSpace();
    void dynamicDefaultKeysAreNotPersisted();
    void configDataIsReadOnlyFromOutside();
    void stationCodesAreRuntimeDerivedOnly();
    void credentialsAreNotPersistedWithoutKeepFlag();
    void credentialsAreNotWrittenBeforeDebouncedCommit();
    void secretIsNotProtectedWhenRememberUnchecked();
    void nestedInputIsNotOverwrittenByStaleProtect();
    void unchangedSecretIsNotReProtected();
    void removeInvalidatesProtectCache();
    void removeYieldsToNestedRewrite();
    void clearAllIsPersistedImmediately();
    void clearAllSurvivesFinalCommit();
    void clearAllIgnoresFallbackDomainKeys();
    void silentCarModeRoundTripsAndClamps();
    void silentCarModeMapsToWebsiteValues();
    void fixedTimeOptimizeRoundTripsAndClamps();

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
        QStringLiteral("cdn_proxy/enabled"),
        QStringLiteral("cdn_proxy/ip_list"),
        QStringLiteral("cdn_proxy/port"),
        // UI 几何/表头状态由 view 经 ConfigService 自管，不进 ConfigData。
        QStringLiteral("MainWindow/geometry"),
        QStringLiteral("MainWindow/splitter"),
        QStringLiteral("MainWindow/detailColumns"),
        QStringLiteral("MainWindow/tableHeader"),
        QStringLiteral("MainWindow/logVisible"),
        QStringLiteral("MainWindow/listVisible"),
        QStringLiteral("MainWindow/autoRefresh"),
        QStringLiteral("MainWindow/autoRefreshSeconds"),
        QStringLiteral("SettingsDialog/geometry"),
        QStringLiteral("SettingsDialog/tabIndex"),
        // 外观主题：main.cpp 启动读、通用设置页写，均走 ConfigService，不进 ConfigData。
        QStringLiteral("Appearance/Theme"),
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
        core::kAppearanceTheme,
        core::kAppearanceTopGradient,
        core::kCandidateSettingAcceptNewTrain, core::kCandidateSettingAcceptNoSeat, core::kCandidateSettingCandidateTicket, core::kCandidateSettingEndCandidateIndex,
        core::kCandidateSettingExtraDate, core::kCandidateSettingExtraDate2, core::kCandidateSettingExtraDate2En, core::kCandidateSettingExtraDateEn,
        core::kCandidateSettingExtraEndHour, core::kCandidateSettingExtraStartHour, core::kCandidateSettingForceCandidate, core::kCandidateSettingOnlyCandidate,
        core::kCandidateSettingPrioCandidate, core::kCdnProxyEnabled, core::kCdnProxyIpList,
        core::kCdnProxySelectedIp, core::kCdnProxyPort, core::kCdnDnsRegion, core::kCdnDnsMode,
        core::kEmailNotifyAdvanceMode, core::kEmailNotifyAuthCode,
        core::kEmailNotifyEmailEnableSsl, core::kEmailNotifyEmailNotifyEn, core::kEmailNotifyEmailPort, core::kEmailNotifyEmailServer,
        core::kEmailNotifyKeepAuthCode, core::kEmailNotifyReceiverMailAddress, core::kEmailNotifySenderMailDdress,         core::kGrabSettingAcceptNewTrain,
        core::kGrabSettingAutoFrozenTrain, core::kGrabSettingFastSubmit,
        core::kGrabSettingFixedTimeOptimize,
        core::kGrabSettingFrozenSeconds, core::kGrabSettingGrabCustom, core::kGrabSettingGrabFixedTime,
        core::kGrabSettingGrabMode, core::kGrabSettingGrabRandom, core::kGrabSettingGrabSeconds, core::kGrabSettingGrabShort, core::kGrabSettingGrabTicketDate,
        core::kGrabSettingGrabTicketTime, core::kGrabSettingNewTrainEndHour, core::kGrabSettingNewTrainStartHour,
        core::kGrabSettingQueryMidStation, core::kGrabSettingSilentCarMode, core::kLoginKeepPasswd, core::kLoginPasswd, core::kLoginUsername,
        core::kPaySettingActivePay, core::kPaySettingPayMethod, core::kQueryTicketAnonymousQuery,
        core::kQueryTicketFromStationName, core::kQueryTicketToStationName,
        core::kQueryTicketTourDate, core::kSeatTypePriceHighSeatType, core::kSeatTypePriceLowSeatType, core::kSeatTypePriceLowSufficient,
        core::kSeatTypeSelectedSeatType, core::kSeatTypeStrictSeatType, core::kSeatTypeSufficientSeatType, core::kSettingAutoSyncServerTime,
        core::kSettingDepartureEndHour, core::kSettingDepartureStartHour,
        core::kSettingFilterSameCityStation, core::kSettingCustomMusic,
        core::kSettingCustomMusicPath, core::kSettingMusicIndex, core::kSettingPlayMusic, core::kSettingStopAfterTime,
        core::kSettingTimeServer, core::kTicketPartialSubmit, core::kTrainBeginHour, core::kTrainBeginMinute,
        core::kTrainEndHour, core::kTrainEndMinute, core::kTrainPreferD, core::kTrainPreferG,
        core::kTrainPreferTimeRange, core::kTrainStrictStartTime, core::kTrainStrictTrain, core::kTrainSufficientTicket,
        core::kTrainTravelTimeShort, core::kWxNotifyEnable, core::kWxNotifyKeepSendKey, core::kWxNotifySendKey,
        core::kWebhookNotifyEnable, core::kWebhookNotifyFormat, core::kWebhookNotifyKeepUrl, core::kWebhookNotifyUrl,
        core::kMainWindowGeometry, core::kMainWindowSplitter, core::kMainWindowDetailColumns,
        core::kMainWindowTableHeader, core::kMainWindowLogVisible, core::kMainWindowListVisible,
        core::kMainWindowAutoRefresh, core::kMainWindowAutoRefreshSeconds,
        core::kSettingsDialogGeometry, core::kSettingsDialogTabIndex,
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
    // UI 状态二进制块也要能原样往返（含 \0，防止被按字符串截断）。
    const QByteArray geometryBytes(QByteArray::fromHex("010003000000ff"));
    store.setValue(core::kMainWindowGeometry, geometryBytes);
    store.sync();

    QCOMPARE(store.value(core::kGrabSettingGrabShort).toBool(), false);
    QCOMPARE(store.value(core::kGrabSettingFrozenSeconds).toInt(), 42);
    QCOMPARE(store.value(core::kSettingTimeServer).toString(), QStringLiteral("ntp.example.com"));
    QCOMPARE(store.value(core::kSeatTypeSelectedSeatType).toStringList(),
             (QStringList{QStringLiteral("硬卧"), QStringLiteral("软卧")}));
    QCOMPARE(store.value(core::kMainWindowGeometry).toByteArray(), geometryBytes);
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

void ConfigTest::storedBoolStringKeepsMeaning()
{
    // QSettings 把 bool 落成字符串，读回来是 QString；"false" 绝不能被
    // QVariant::toBool() 当成 true（Qt 对任意非空串都返回 true）。
    const core::ConfigField *field = core::findConfigField(
        QString::fromLatin1(core::kCandidateSettingPrioCandidate));
    QVERIFY(field != nullptr);

    const QVariant fromDiskFalse = core::coerceConfigValue(
        *field, QVariant(QStringLiteral("false")));
    QVERIFY(fromDiskFalse.isValid());
    QCOMPARE(fromDiskFalse.typeId(), QMetaType::Bool);
    QCOMPARE(fromDiskFalse.toBool(), false);

    const QVariant fromDiskTrue = core::coerceConfigValue(
        *field, QVariant(QStringLiteral("true")));
    QVERIFY(fromDiskTrue.isValid());
    QCOMPARE(fromDiskTrue.toBool(), true);
}

void ConfigTest::boolStringAcceptsCommonSpelling()
{
    const core::ConfigField *field = core::findConfigField(
        QString::fromLatin1(core::kLoginKeepPasswd));
    QVERIFY(field != nullptr);

    const QStringList truthy{QStringLiteral("1"), QStringLiteral("TRUE"),
                             QStringLiteral(" True ")};
    for (const QString &text : truthy) {
        QCOMPARE(core::coerceConfigValue(*field, QVariant(text)).toBool(), true);
    }
    const QStringList falsy{QStringLiteral("0"), QStringLiteral("False"),
                            QStringLiteral(" false "), QString()};
    for (const QString &text : falsy) {
        const QVariant coerced = core::coerceConfigValue(*field, QVariant(text));
        QVERIFY(coerced.isValid());
        QCOMPARE(coerced.toBool(), false);
    }
}

void ConfigTest::nonBooleanStringIsRejected()
{
    const core::ConfigField *field = core::findConfigField(
        QString::fromLatin1(core::kPaySettingActivePay));
    QVERIFY(field != nullptr);
    if (!field) {
        return;
    }

    // 无法识别的串必须返回无效值：读取回落默认、写入直接拒绝，
    // 不能像 QVariant::toBool() 那样静默变成 true。
    const QStringList bad{QStringLiteral("yes"), QStringLiteral("on"),
                          QStringLiteral("2"), QStringLiteral("abc")};
    for (const QString &text : bad) {
        QVERIFY(!core::coerceConfigValue(*field, QVariant(text)).isValid());
    }
}

void ConfigTest::boolStringWriteIsCoercedBeforePersist()
{
    core::ConfigStore store;
    store.setValue(core::kLoginKeepPasswd, QStringLiteral("false"));
    store.sync();
    QCOMPARE(store.value(core::kLoginKeepPasswd, true).toBool(), false);

    // 非法串在写入口就被拒绝，磁盘上仍保留刚才的 false。
    store.setValue(core::kLoginKeepPasswd, QStringLiteral("garbage"));
    store.sync();
    QCOMPARE(store.value(core::kLoginKeepPasswd, true).toBool(), false);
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
    QCOMPARE(data.notifySetting.webhookNotify.enable, false);
    QCOMPARE(data.notifySetting.webhookNotify.keepUrl, true);
    QCOMPARE(data.notifySetting.webhookNotify.format, QStringLiteral("generic"));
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
// 失效场景：每次 setValue 都整份重载 + publish，批量改 N 项就是 N 次跨线程通知。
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

// 写入契约承诺"每次真实写入都落盘"。失效场景：模型同步后提前 return，
// 只靠 300ms 去抖提交；强杀会丢最后一段。这里用另一个 QSettings 实例直接读盘，
// 不调用 store.sync()/commitNow()，锁定即时持久化承诺。值未变的写入会被跳过，
// 但这里写入的是新值（before+991），必然落盘。
void ConfigTest::setValueIsVisibleOnDiskImmediately()
{
    core::ConfigStore store;
    const QByteArray key(core::kGrabSettingFrozenSeconds);
    const int before = store.value(QString::fromLatin1(key)).toInt();
    store.setValue(QString::fromLatin1(key), before + 991);

    QSettings raw;
    raw.sync();
    QCOMPARE(raw.value(QString::fromLatin1(key)).toInt(), before + 991);

    store.setValue(QString::fromLatin1(key), before);
    raw.sync();
}

// 跨线程投递前的 ensureFresh() 是版本号 COW：活配置没变时复用同一份不可变快照，
// 不再每次投递都深拷贝整份 ConfigData（7 个结构）。
void ConfigTest::ensureFreshReusesSnapshotWhenUnchanged()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();  // 对齐版本计数与已发布快照
    const AppConfig::ConfigSnapshot before = appConfig.snapshot();

    appConfig.ensureFresh();
    QVERIFY2(appConfig.snapshot().get() == before.get(),
             "unchanged config must reuse the published shared_ptr");
    appConfig.ensureFresh();
    QVERIFY2(appConfig.snapshot().get() == before.get(),
             "repeated ensureFresh() must stay copy-free");
}

// 活对象有两类写入口：经 ConfigStore 的持久化键，以及 setStationCodes() /
// setStudentTicket() 这种没有配置键的运行期派生量。后者最容易漏标版本——
// 漏了网络线程就一直读旧三字码 / 旧学生票开关。
void ConfigTest::ensureFreshRefreshesAfterLiveModelWrites()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const AppConfig::ConfigSnapshot before = appConfig.snapshot();

    core::ConfigStore store;
    store.setValue(core::kGrabSettingFrozenSeconds, 4242);
    appConfig.ensureFresh();
    QVERIFY(appConfig.snapshot().get() != before.get());
    QCOMPARE(appConfig.snapshot()->getGrabTicketSetting().frozenSeconds, 4242);

    const AppConfig::ConfigSnapshot afterStoreWrite = appConfig.snapshot();
    appConfig.data().setStationCodes(QStringLiteral("VNP"), QStringLiteral("BJP"));
    appConfig.ensureFresh();
    QVERIFY2(appConfig.snapshot().get() != afterStoreWrite.get(),
             "runtime-derived station codes must invalidate the snapshot");
    QCOMPARE(appConfig.snapshot()->getUserConfig().staFromCode, QStringLiteral("VNP"));
    QCOMPARE(appConfig.snapshot()->getUserConfig().staToCode, QStringLiteral("BJP"));

    const AppConfig::ConfigSnapshot afterDerived = appConfig.snapshot();
    appConfig.ensureFresh();
    QVERIFY(appConfig.snapshot().get() == afterDerived.get());

    // 学生票复选框是纯运行期状态：改活模型要刷新快照，但整份提交后重载仍为默认。
    appConfig.data().setStudentTicket(true);
    appConfig.ensureFresh();
    QVERIFY(appConfig.snapshot()->getGrabTicketSetting().isStudent);
    appConfig.commitNow();
    ConfigData reloaded;
    reloaded.loadFromStore();
    QVERIFY(!reloaded.grabSetting.isStudent);

    // AppConfig 是跨用例共享的单例：复原活模型，避免污染后面的用例。
    store.setValue(core::kGrabSettingFrozenSeconds,
                   before->getGrabTicketSetting().frozenSeconds);
    appConfig.data().setStationCodes(before->getUserConfig().staFromCode,
                                     before->getUserConfig().staToCode);
    appConfig.data().setStudentTicket(before->getGrabTicketSetting().isStudent);
    appConfig.commitNow();
}

// 单向"装载"之外还要有反向"保存"：整份模型写盘后再装载，值必须原样回来，
// 派生字段（grabMode、出发时间区间、抓票时刻）也要能往返。
// 未勾选“记住授权码 / 记住 SendKey”时，秘密既不随单键直写落盘，
// 也不随退出时的整份提交落盘；旧落盘值必须被清掉。
void ConfigTest::secretKeepFlagsGatePersistence()
{
    core::ConfigStore store;
    store.setValue(core::kEmailNotifyAuthCode, QStringLiteral("old-auth-code"));
    store.setValue(core::kWxNotifySendKey, QStringLiteral("old-send-key"));
    store.setValue(core::kWebhookNotifyUrl, QStringLiteral("https://example.com/old-hook"));
    store.sync();
    QVERIFY(store.contains(core::kEmailNotifyAuthCode));
    QVERIFY(store.contains(core::kWxNotifySendKey));
    QVERIFY(store.contains(core::kWebhookNotifyUrl));

    ConfigData data;
    data.loginInfo.keepPasswd = true;  // 默认关闭，显式打开以验证门控按开关分流
    data.notifySetting.emailNotify.keepAuthCode = false;
    data.notifySetting.wxNotify.keepSendKey = false;
    data.notifySetting.webhookNotify.keepUrl = false;
    data.notifySetting.emailNotify.authCode = QStringLiteral("memory-only-auth");
    data.notifySetting.wxNotify.sendKey = QStringLiteral("memory-only-key");
    data.notifySetting.webhookNotify.url = QStringLiteral("https://example.com/memory-only-hook");
    QVERIFY(!data.isSecretPersistable(core::kEmailNotifyAuthCode));
    QVERIFY(!data.isSecretPersistable(core::kWxNotifySendKey));
    QVERIFY(!data.isSecretPersistable(core::kWebhookNotifyUrl));
    QVERIFY(data.isSecretPersistable(core::kLoginPasswd));
    data.saveToStore();
    QVERIFY(!store.contains(core::kEmailNotifyAuthCode));
    QVERIFY(!store.contains(core::kWxNotifySendKey));
    QVERIFY(!store.contains(core::kWebhookNotifyUrl));

    // 单键直写路径（AppConfig::isPersistableKey）与整份提交共用同一口径。
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    {
        core::ConfigStore liveStore;
        liveStore.setValue(core::kEmailNotifyKeepAuthCode, false);
        liveStore.setValue(core::kWxNotifyKeepSendKey, false);
        liveStore.setValue(core::kWebhookNotifyKeepUrl, false);
        liveStore.sync();
    }
    QVERIFY(!AppConfig::isPersistableKey(core::kEmailNotifyAuthCode));
    QVERIFY(!AppConfig::isPersistableKey(core::kWxNotifySendKey));
    QVERIFY(!AppConfig::isPersistableKey(core::kWebhookNotifyUrl));
    {
        core::ConfigStore liveStore;
        liveStore.setValue(core::kEmailNotifyKeepAuthCode, true);
        liveStore.setValue(core::kWxNotifyKeepSendKey, true);
        liveStore.setValue(core::kWebhookNotifyKeepUrl, true);
        liveStore.sync();
    }
    QVERIFY(AppConfig::isPersistableKey(core::kEmailNotifyAuthCode));
    QVERIFY(AppConfig::isPersistableKey(core::kWxNotifySendKey));
    QVERIFY(AppConfig::isPersistableKey(core::kWebhookNotifyUrl));
}

void ConfigTest::saveToStoreRoundTripsThroughLoad()
{
    ConfigData saved;
    saved.grabSetting.frozenSeconds = 314;
    saved.grabSetting.fixedTimeGrab = true;
    saved.grabSetting.grabMode = EFASTINTERVAL;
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
    QCOMPARE(loaded.grabSetting.grabMode, EFASTINTERVAL);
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
    rememberCredentials();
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

// 秘密字段只有一种对外表示：写入明文，value() 读出的就是明文。
// guard 外（磁盘解码）与 guard 内（活模型直返）必须拿到同一份，
// 且不会被二次解密——用中文明文让"误解密成乱码"无处遁形。
void ConfigTest::secretReadBackEqualsPlaintext()
{
    rememberCredentials();
    const QString plain = QStringLiteral("明文口令-hunter2");
    {
        core::ConfigStore store;
        store.setValue(core::kLoginPasswd, plain);
        store.sync();
    }

    // 磁盘上确实是密文。
    QSettings raw;
    QVERIFY(raw.value(QString::fromLatin1(core::kLoginPasswd)).toString() != plain);

    core::ConfigStore store;
    // guard 外：从磁盘读，持久化层内部解码，调用方拿到明文。
    QCOMPARE(store.value(core::kLoginPasswd).toString(), plain);
    // guard 内：从活模型读，本就是明文，绝不能被再解一次。
    {
        core::ConfigStore::ConfigWriteGuard guard;
        QCOMPARE(store.value(core::kLoginPasswd).toString(), plain);
    }
    // 两条路径归一：不再有"一个明文、一个密文"的三种表示。
    QCOMPARE(store.value(core::kLoginPasswd).toString(), plain);

    // ConfigData::loadFromStore() 走同一条 value() 路径，装载结果也是明文。
    ConfigData data;
    data.loadFromStore();
    QCOMPARE(data.loginInfo.passwd, plain);
}

// 解密失败必须显式报错：不能把密文/乱码静默当成"没设置密码"。
//
// 同时守住另一条：磁盘上的原密文必须原样保留。失效场景：在这里回落默认值，
// 随后整份提交（saveToStore）会把默认值写回磁盘、把原密文抹掉——
// 用户换回原机器也再也拿不回原凭据。
void ConfigTest::failedSecretDecodeReportsExplicitError()
{
    rememberCredentials();
    {
        core::ConfigStore store(/*syncModel=*/false);
        store.setValue(core::kLoginPasswd, QStringLiteral("will-not-decode"));
        store.sync();
    }

    // 换成解不开的实现：模拟换机器、DPAPI 损坏或数据被改坏。
    ScopedCodec codec(&g_failingSecretCodec);

    // ignoreMessage 同时断言"确实报了错"和"错误文本明确指向这个键"。
    QTest::ignoreMessage(QtWarningMsg,
                         "config secret login/passwd failed to decode - kept on disk, not overwritten");

    core::ConfigStore store(/*syncModel=*/false);
    // 解不开时对调用方表现为空明文，而不是密文或乱码。
    QCOMPARE(store.value(core::kLoginPasswd).toString(), QString());
}

// 解不开的密文不能被整份提交抹掉。
//
// 这是"解码失败保留原值"的核心。失效场景：解码失败后回落默认值，
// saveToStore() 随即把默认值写回磁盘，原密文就此消失。
void ConfigTest::undecodableSecretCiphertextSurvivesFullCommit()
{
    rememberCredentials();
    const QString key = QString::fromLatin1(core::kLoginPasswd);
    {
        core::ConfigStore store(/*syncModel=*/false);
        store.setValue(core::kLoginPasswd, QStringLiteral("will-not-decode"));
        store.sync();
    }
    QSettings raw;
    const QString ciphertext = raw.value(key).toString();
    QVERIFY(!ciphertext.isEmpty());

    // 换成解不开的实现后读一次：调用方拿到空明文，但磁盘上的密文不动。
    {
        ScopedCodec codec(&g_failingSecretCodec);
        QTest::ignoreMessage(QtWarningMsg,
                             "config secret login/passwd failed to decode - kept on disk, not overwritten");
        core::ConfigStore store(/*syncModel=*/false);
        QCOMPARE(store.value(core::kLoginPasswd).toString(), QString());
    }
    QVERIFY(core::ConfigStore::isUndecodableSecret(key));

    // 整份提交（退出时的 commitNow 就是它）不能把这份密文删掉或换成默认值。
    ConfigData data;
    data.loginInfo.keepPasswd = true;
    data.saveToStore();
    QSettings after;
    QCOMPARE(after.value(key).toString(), ciphertext);
}

// 没有可用的保管后端时，秘密不落盘：既不写明文，也不写"伪密文"。
//
// 失效场景：在平台保护失败时回落到内置密钥的 SM4——密钥写在二进制里，
// 那不是加密。宁可让用户每次重新输入。
void ConfigTest::secretIsNotPersistedWithoutBackend()
{
    const QString key = QString::fromLatin1(core::kLoginPasswd);
    QSettings raw;
    raw.remove(key);
    raw.sync();

    // 本用例测"有记住需求、但没有后端"：必须显式勾选。 后未勾选时
    // 写入口直接跳过 protect，根本不会触发下面的 no-backend 告警。
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const bool oldKeep = appConfig.data().getUserLoginInfo().keepPasswd;
    rememberCredentials();

    {
        ScopedCodec codec(&g_noBackendSecretCodec);
        QTest::ignoreMessage(QtWarningMsg, "config secret login/passwd not persisted: no backend");

        core::ConfigStore store;
        store.setValue(core::kLoginPasswd, QStringLiteral("hunter2"));
        store.sync();
    }

    // 磁盘上什么都没有：既不是明文，也不是任何形式的密文。
    QVERIFY(!raw.contains(key));
    QVERIFY(raw.value(key).toString().isEmpty());

    // 复原单例活模型，别污染后续用例。
    core::ConfigStore restore;
    restore.setValue(core::kLoginKeepPasswd, oldKeep);
    appConfig.commitNow();
}

// grab_mode 是模式的唯一真相：新键存在时直接采用，不受历史布尔干扰；
// 只有旧配置（没有 grab_mode）才从历史布尔迁移一次。
void ConfigTest::grabModeMigrationAndSingleTruth()
{
    core::ConfigStore store;
    // 新键与历史布尔冲突：新键必须胜出。
    store.setValue(core::kGrabSettingGrabMode, int(ECUSTOM));
    store.setValue(core::kGrabSettingGrabCustom, false);
    store.setValue(core::kGrabSettingGrabRandom, true);
    store.sync();
    ConfigData data;
    data.loadFromStore();
    QCOMPARE(data.grabSetting.grabMode, ECUSTOM);

    // 旧配置只有历史布尔：random=true 迁移为 ERANDOM。
    store.remove(core::kGrabSettingGrabMode);
    store.setValue(core::kGrabSettingGrabCustom, false);
    store.setValue(core::kGrabSettingGrabRandom, true);
    store.sync();
    ConfigData legacy;
    legacy.loadFromStore();
    QCOMPARE(legacy.grabSetting.grabMode, ERANDOM);

    // 单键写 grab_mode 立即更新模型，不需要经过磁盘反推。
    legacy.setValue(QString::fromLatin1(core::kGrabSettingGrabMode), int(EFASTINTERVAL));
    QCOMPARE(legacy.grabSetting.grabMode, EFASTINTERVAL);

    // 旧值 4 继续代表“高频轮询”，它不能被解释成“按时刻触发”。
    store.setValue(QString::fromLatin1(core::kGrabSettingGrabMode), 4);
    store.setValue(QString::fromLatin1(core::kGrabSettingGrabFixedTime), false);
    store.sync();
    ConfigData fast;
    fast.loadFromStore();
    QCOMPARE(fast.grabSetting.grabMode, EFASTINTERVAL);
    QVERIFY(!fast.grabSetting.fixedTimeGrab);

    // 反过来，勾选了按时刻触发也不能改动刷票模式。
    store.setValue(QString::fromLatin1(core::kGrabSettingGrabMode), int(ESHORTINTERVAL));
    store.setValue(QString::fromLatin1(core::kGrabSettingGrabFixedTime), true);
    store.sync();
    ConfigData scheduled;
    scheduled.loadFromStore();
    QCOMPARE(scheduled.grabSetting.grabMode, ESHORTINTERVAL);
    QVERIFY(scheduled.grabSetting.fixedTimeGrab);
}

// 初始化保护：guard 期间 value() 以活模型为准，避免磁盘上尚未提交的旧值
// 覆盖用户刚改的设置。
void ConfigTest::writeGuardPrefersLiveModel()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const int before = appConfig.snapshot()->getGrabTicketSetting().frozenSeconds;

    // 只改活模型，不提交（模拟用户刚改完、磁盘还是旧值）。
    // 模型改值走 setValue()，不再靠非 const 字段访问器。
    appConfig.data().setValue(QString::fromLatin1(core::kGrabSettingFrozenSeconds), before + 7);
    {
        core::ConfigStore::ConfigWriteGuard guard;
        core::ConfigStore store;
        QCOMPARE(store.value(core::kGrabSettingFrozenSeconds).toInt(), before + 7);
    }
    // 恢复模型，避免污染后续用例。
    appConfig.data().setValue(QString::fromLatin1(core::kGrabSettingFrozenSeconds), before);
}

// 初始化保护：guard 期间 setValue 只同步模型、不落盘。
void ConfigTest::writeGuardDoesNotWriteDisk()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const int before = appConfig.snapshot()->getGrabTicketSetting().frozenSeconds;

    {
        core::ConfigStore::ConfigWriteGuard guard;
        core::ConfigStore store;
        store.setValue(core::kGrabSettingFrozenSeconds, before + 99);
        QCOMPARE(appConfig.data().getGrabTicketSetting().frozenSeconds, before + 99);
        // 磁盘上仍是旧值（或不存在，回落默认值）。
        QSettings raw;
        const QVariant onDisk = raw.value(QString::fromLatin1(core::kGrabSettingFrozenSeconds));
        QVERIFY(!onDisk.isValid() || onDisk.toInt() != before + 99);
    }
    // 恢复模型。
    appConfig.data().setValue(QString::fromLatin1(core::kGrabSettingFrozenSeconds), before);
}

// 秘密编解码可能在 GUI 配置写路径里跑嵌套事件循环，期间的
// 用户写入被 ConfigWriteGuard 收进活模型。这些改动必须在外层 commitNow 收口后
// 由 pending 补提交落盘，否则"界面改了、磁盘没写"，模型与配置在后续窗口不一致。
void ConfigTest::nestedWriteDuringCommitIsPersistedByPendingCommit()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();

    // 放一条非空秘密，保证 saveToStore 会调用 codec->protect() 触发嵌套写入。
    rememberCredentials();
    {
        core::ConfigStore store;
        store.setValue(core::kLoginPasswd, QStringLiteral("secret-for-nested-test"));
    }
    appConfig.commitNow();

    g_nestedWriteSecretCodec.fired = false;
    {
        ScopedCodec codec(&g_nestedWriteSecretCodec);
        appConfig.commitNow();  // saveToStore → protect() → 嵌套 setValue(frozenSeconds=999)
    }
    QVERIFY2(g_nestedWriteSecretCodec.fired, "nested write must have been triggered");

    // 嵌套写入的键必须已落盘（pending 补提交的产物）。
    QSettings raw;
    QCOMPARE(raw.value(QString::fromLatin1(core::kGrabSettingFrozenSeconds)).toInt(), 999);
    QCOMPARE(appConfig.data().getGrabTicketSetting().frozenSeconds, 999);

    // 清理：把测试写入的凭据与 frozenSeconds 恢复，避免污染后续用例。
    rememberCredentials();
    {
        core::ConfigStore store;
        store.setValue(core::kLoginPasswd, QString());
        store.setValue(core::kGrabSettingFrozenSeconds, 120);
    }
    appConfig.commitNow();
}

// UI 自管、没有 binding.set 的键在 guard 下既不能同步模型也不能落盘。
// 不能静默吞掉：必须显式告警，并留下可供断言的诊断记录。
void ConfigTest::writeGuardReportsUiOwnedWrite()
{
    const QString key = QString::fromLatin1(core::kSeatTypeSelectedSeatType);
    const QStringList keep = { QStringLiteral("keep-me") };
    const QStringList attempt = { QStringLiteral("must-not-replace") };

    core::ConfigStore::takeSuppressedWrites();  // 清掉前面用例的残留
    {
        core::ConfigStore store;
        store.setValue(core::kSeatTypeSelectedSeatType, keep);
        store.sync();
    }

    {
        core::ConfigStore::ConfigWriteGuard guard;
        core::ConfigStore store;
        QTest::ignoreMessage(QtWarningMsg,
            "config key seat_type/selected_seat_type is not model-owned - "
            "write suppressed inside ConfigWriteGuard");
        store.setValue(core::kSeatTypeSelectedSeatType, attempt);
    }

    const QList<core::ConfigStore::SuppressedWrite> suppressed =
        core::ConfigStore::takeSuppressedWrites();
    QCOMPARE(suppressed.size(), 1);
    QCOMPARE(suppressed.first().key, key);
    QCOMPARE(suppressed.first().op, core::ConfigStore::SuppressedWrite::Op::Set);

    // 磁盘保留原值，既没被 guard 期间的写入覆盖，也没被静默删掉。
    QSettings raw;
    QCOMPARE(raw.value(key).toStringList(), keep);
}

// guard 下的 remove 同样不能静默忽略：完整跳过，但要显式告警并收集诊断。
void ConfigTest::writeGuardReportsSuppressedRemove()
{
    const QString key = QString::fromLatin1(core::kSeatTypeSelectedSeatType);
    core::ConfigStore::takeSuppressedWrites();
    {
        core::ConfigStore store;
        store.setValue(core::kSeatTypeSelectedSeatType, QStringList{ QStringLiteral("keep-me") });
        store.sync();
    }

    {
        core::ConfigStore::ConfigWriteGuard guard;
        core::ConfigStore store;
        QTest::ignoreMessage(QtWarningMsg,
            "config key seat_type/selected_seat_type remove suppressed inside ConfigWriteGuard");
        store.remove(core::kSeatTypeSelectedSeatType);
    }

    const QList<core::ConfigStore::SuppressedWrite> suppressed =
        core::ConfigStore::takeSuppressedWrites();
    QCOMPARE(suppressed.size(), 1);
    QCOMPARE(suppressed.first().key, key);
    QCOMPARE(suppressed.first().op, core::ConfigStore::SuppressedWrite::Op::Remove);

    QSettings raw;
    QVERIFY(raw.contains(key));
}

// 非 GUI 线程写配置必须在写盘前就被拒绝。失效场景：先写 QSettings、noteExternalWrite
// 再因线程返回 false，模型没同步 → 下次整份提交把磁盘覆盖回去，写入静默丢失。
void ConfigTest::nonGuiThreadWriteIsRefused()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const QString key = QString::fromLatin1(core::kGrabSettingFrozenSeconds);
    const int before = appConfig.snapshot()->getGrabTicketSetting().frozenSeconds;

    {
        core::ConfigStore store;
        store.setValue(core::kGrabSettingFrozenSeconds, before);
        store.sync();
    }

    QTest::ignoreMessage(QtWarningMsg,
        "config key grab_setting/frozen_seconds written from a non-GUI thread - "
        "write refused (nothing changed)");
    bool workerDone = false;
    QThread *worker = QThread::create([&]() {
        core::ConfigStore store;
        store.setValue(core::kGrabSettingFrozenSeconds, before + 42);
        workerDone = true;
    });
    worker->start();
    QVERIFY(worker->wait(3000));
    delete worker;
    QVERIFY(workerDone);

    // 模型与磁盘都保持原值——工作线程的写入既没落盘也没进模型。
    QCOMPARE(appConfig.snapshot()->getGrabTicketSetting().frozenSeconds, before);
    QSettings raw;
    QCOMPARE(raw.value(key).toInt(), before);
}

// 抑制状态必须挂在 AppConfig（全局、跨线程可见），而不是 ConfigStore 的 thread_local：
// 否则主线程持有 guard 时工作线程看不到，就会在错误的一侧落盘。
void ConfigTest::nonGuiReadDuringWriteSuspendDoesNotAbort()
{
    // 写挂起窗口里 value() 会去读活模型（data()）。失效场景：对非 GUI
    // 线程直接 qFatal，工作线程读一次配置就把整个进程 abort。现在 liveDataForRead()
    // 返回空指针、安全回落到磁盘值；能走到断言就说明进程没被中止。
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const int expected = appConfig.snapshot()->getGrabTicketSetting().frozenSeconds;
    {
        core::ConfigStore store;
        store.setValue(core::kGrabSettingFrozenSeconds, expected);
        store.sync();
    }

    bool workerDone = false;
    int readBack = -1;
    bool persistable = false;
    {
        core::ConfigStore::ConfigWriteGuard guard;   // 主线程持有写挂起
        QThread *worker = QThread::create([&]() {
            core::ConfigStore store;                 // syncModel=true，默认
            readBack = store.value(core::kGrabSettingFrozenSeconds, -99).toInt();
            persistable = AppConfig::isPersistableKey(core::kGrabSettingFrozenSeconds);
            workerDone = true;
        });
        worker->start();
        QVERIFY(worker->wait(3000));                 // 若 qFatal，整个测试进程已崩
        delete worker;
    }
    QVERIFY(workerDone);
    QCOMPARE(readBack, expected);                    // 回落到磁盘值，不是 -99
    QVERIFY(persistable);
}

void ConfigTest::writeSuspendIsVisibleAcrossThreads()
{
    QVERIFY(!AppConfig::isWriteSuspended());
    {
        core::ConfigStore::ConfigWriteGuard guard;
        QVERIFY(AppConfig::isWriteSuspended());

        bool seenSuspended = false;
        QThread *worker = QThread::create([&]() {
            seenSuspended = AppConfig::isWriteSuspended();
        });
        worker->start();
        QVERIFY(worker->wait(3000));
        delete worker;
        QVERIFY(seenSuspended);  // thread_local 实现下这里会是 false
    }
    QVERIFY(!AppConfig::isWriteSuspended());
}

// 绑定表的 get/set 必须互逆：把 get 出来的值原样喂回 set，再 get 一次，
// 表示空间不能漂移。这条守住 grab_ticket_time 的 "HH:mm:ss"、music_index 的
// 文件名下标、候补分钟下标等派生键——它们不是简单的成员直读直写。
void ConfigTest::bindingGetSetRoundTrips()
{
    ConfigData src;
    src.grabSetting.grabTicketHour = 9;
    src.grabSetting.grabTicketMinute = 5;
    src.grabSetting.grabTicketSecond = 7;
    src.grabSetting.grabMode = EFASTINTERVAL;
    src.generalSetting.musicPath = QStringLiteral("music/preset3.mp3");
    src.candidateSetting.selectedEndCandidateMinutes = 120; // minutesList 下标 2
    src.notifySetting.emailNotify.emailPort = 587;
    src.paySetting.payMethod = EWXPAY;
    src.notifySetting.emailNotify.receiverEmailAddress =
        QVector<QString>{QStringLiteral("a@x.com"), QStringLiteral("b@x.com")};

    int checked = 0;
    for (const core::ConfigBinding &binding : core::configBindings()) {
        if (binding.get == nullptr || binding.set == nullptr) {
            continue;
        }
        const QString key = QLatin1String(binding.key);
        const QVariant original = binding.get(src);
        QVERIFY2(original.isValid(), qPrintable(key));

        ConfigData probe;
        binding.set(probe, original);
        const QVariant roundTripped = binding.get(probe);
        QVERIFY2(roundTripped.isValid(), qPrintable(key));
        QVERIFY2(roundTripped == original,
                 qPrintable(key + QStringLiteral(": ") + original.toString() +
                            QStringLiteral(" -> ") + roundTripped.toString()));
        ++checked;
    }
    QVERIFY(checked > 60); // 绑定表大部分键都必须参与，防止空跑
}

// schema 默认值经归一化后必须和全新模型的 getter 值一致。
// grab_ticket_time 的 "" 若不归一化就永远不等于 "00:00:00"，导致反复落盘。
void ConfigTest::defaultsAreNormalizedToGetterSpace()
{
    const ConfigData fresh;
    for (const core::ConfigField &field : core::configFields()) {
        const QString key = QLatin1String(field.key);
        if (!field.defaultValue.isValid()) {
            continue; // 动态默认键单独测
        }
        const core::ConfigBinding *binding = core::findConfigBinding(key);
        QVERIFY2(binding != nullptr, qPrintable(key));
        if (binding->get == nullptr) {
            continue; // 界面自管的键（已选席别）没有 getter，不参与模型往返
        }

        const QVariant declared = core::effectiveDefaultValue(field);
        const QVariant normalized = core::normalizedDefaultOf(*binding, declared);
        QVERIFY2(normalized.isValid(), qPrintable(key));
        QVERIFY2(normalized == binding->get(fresh),
                 qPrintable(key + QStringLiteral(": schema=") + declared.toString() +
                            QStringLiteral(" normalized=") + normalized.toString() +
                            QStringLiteral(" fresh=") + binding->get(fresh).toString()));
    }
}

// 动态默认键（候补额外日期）和派生默认值键都不得因"默认值"被写盘，
// 这样 contains()/fallback 的"没配置过"分支才不会被永久遮蔽。
void ConfigTest::dynamicDefaultKeysAreNotPersisted()
{
    const QString today = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd"));

    ConfigData data;
    data.candidateSetting.extraCandidateDate = today;
    data.candidateSetting.extraCandidateDate2 = today;
    // grab_ticket_time 保持全新模型的 0:0:0，getter 给出 "00:00:00"
    QCOMPARE(data.grabSetting.grabTicketHour, 0);
    data.saveToStore();

    QSettings raw;
    QVERIFY(!raw.contains(QLatin1String(core::kCandidateSettingExtraDate)));
    QVERIFY(!raw.contains(QLatin1String(core::kCandidateSettingExtraDate2)));
    QVERIFY(!raw.contains(QLatin1String(core::kGrabSettingGrabTicketTime)));

    core::ConfigStore store(/*syncModel=*/false);
    QVERIFY(!store.contains(core::kCandidateSettingExtraDate));
    // value() 未命中时要回落到运行时的动态默认，而不是无效 QVariant
    QCOMPARE(store.value(core::kCandidateSettingExtraDate).toString(), today);

    // 真正改过的日期必须落盘，且 contains() 为真
    const QString picked = QStringLiteral("2030-01-01");
    data.candidateSetting.extraCandidateDate = picked;
    data.saveToStore();
    QVERIFY(store.contains(core::kCandidateSettingExtraDate));
    QCOMPARE(store.value(core::kCandidateSettingExtraDate).toString(), picked);
}

// 模型对外部只读是编译期契约：一旦有人恢复非 const 访问器，这里先失败，
// 不必等运行时的静态门禁。
void ConfigTest::configDataIsReadOnlyFromOutside()
{
    static_assert(std::is_same_v<decltype(std::declval<ConfigData &>().getUserConfig()),
                                 const UserConfig &>);
    static_assert(std::is_same_v<decltype(std::declval<ConfigData &>().getUserLoginInfo()),
                                 const UserLoginInfo &>);
    static_assert(std::is_same_v<decltype(std::declval<ConfigData &>().getGrabTicketSetting()),
                                 const GrabTicketSetting &>);
    QVERIFY(true);
}

// 三字码是站名 + 站点目录推导出来的运行期状态：有显式入口，但没有配置键。
void ConfigTest::stationCodesAreRuntimeDerivedOnly()
{
    ConfigData data;
    data.setStationCodes(QStringLiteral("VNP"), QStringLiteral("BJP"));
    QCOMPARE(data.getUserConfig().staFromCode, QStringLiteral("VNP"));
    QCOMPARE(data.getUserConfig().staToCode, QStringLiteral("BJP"));

    const QString fakeKey = QStringLiteral("query_ticket/from_station_code");
    QVERIFY(core::findConfigBinding(fakeKey) == nullptr);
    QVERIFY(!data.value(fakeKey).isValid());

    data.saveToStore();
    QSettings raw;
    QVERIFY(!raw.contains(fakeKey));
}

// 未勾选"记住密码"时，凭据仍留在模型里供本次登录使用，但整份提交不能落盘。
void ConfigTest::credentialsAreNotPersistedWithoutKeepFlag()
{
    QSettings raw;
    raw.remove(QString::fromLatin1(core::kLoginUsername));
    raw.remove(QString::fromLatin1(core::kLoginPasswd));

    ConfigData data;
    data.setValue(QString::fromLatin1(core::kLoginKeepPasswd), false);
    data.setValue(QString::fromLatin1(core::kLoginUsername), QStringLiteral("someone"));
    data.setValue(QString::fromLatin1(core::kLoginPasswd), QStringLiteral("a-secret"));
    QCOMPARE(data.getUserLoginInfo().userName, QStringLiteral("someone"));
    QCOMPARE(data.getUserLoginInfo().passwd, QStringLiteral("a-secret"));

    data.saveToStore();
    raw.sync();
    QVERIFY(!raw.contains(QString::fromLatin1(core::kLoginUsername)) ||
            raw.value(QString::fromLatin1(core::kLoginUsername)).toString().isEmpty());
    QVERIFY(!raw.contains(QString::fromLatin1(core::kLoginPasswd)) ||
            raw.value(QString::fromLatin1(core::kLoginPasswd)).toString().isEmpty());

    // 勾选后必须落盘，且磁盘上是密文（测试 codec 的 enc: 前缀）。
    data.setValue(QString::fromLatin1(core::kLoginKeepPasswd), true);
    data.saveToStore();
    raw.sync();
    QCOMPARE(raw.value(QString::fromLatin1(core::kLoginUsername)).toString(),
             QStringLiteral("someone"));
    QCOMPARE(raw.value(QString::fromLatin1(core::kLoginPasswd)).toString(),
             QStringLiteral("enc:a-secret"));
}

// 未勾选"记住密码"时，凭据连一次都不该经过 QSettings：
// 失效场景：先写密文、等 300ms 后的整份提交再删，中间的崩溃窗口会残留密文。
void ConfigTest::credentialsAreNotWrittenBeforeDebouncedCommit()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const bool oldKeep = appConfig.data().getUserLoginInfo().keepPasswd;
    const QString oldUser = appConfig.data().getUserLoginInfo().userName;
    const QString oldPass = appConfig.data().getUserLoginInfo().passwd;

    core::ConfigStore store;
    store.setValue(core::kLoginKeepPasswd, false);
    store.setValue(core::kLoginUsername, QStringLiteral("someone"));
    store.setValue(core::kLoginPasswd, QStringLiteral("a-secret"));

    // 写入口就拦住了：此刻磁盘上没有任何本次登录的凭据，模型里却仍有明文。
    QSettings raw;
    raw.sync();
    QVERIFY2(!raw.contains(QString::fromLatin1(core::kLoginUsername)),
             "username must not touch disk while 'remember' is unchecked");
    QVERIFY2(!raw.contains(QString::fromLatin1(core::kLoginPasswd)),
             "password must not touch disk while 'remember' is unchecked");
    QCOMPARE(appConfig.data().getUserLoginInfo().userName, QStringLiteral("someone"));
    QCOMPARE(appConfig.data().getUserLoginInfo().passwd, QStringLiteral("a-secret"));

    // 勾选后同一个写入口必须照常落盘，且磁盘上是密文。
    store.setValue(core::kLoginKeepPasswd, true);
    store.setValue(core::kLoginPasswd, QStringLiteral("a-secret"));
    raw.sync();
    QCOMPARE(raw.value(QString::fromLatin1(core::kLoginPasswd)).toString(),
             QStringLiteral("enc:a-secret"));

    // 单例跨用例共享：复原活模型与磁盘，别污染后面的用例。
    raw.remove(QString::fromLatin1(core::kLoginPasswd));
    raw.remove(QString::fromLatin1(core::kLoginUsername));
    store.setValue(core::kLoginKeepPasswd, oldKeep);
    store.setValue(core::kLoginUsername, oldUser);
    store.setValue(core::kLoginPasswd, oldPass);
    appConfig.commitNow();
}

// 未勾选"记住密码"时，秘密写入口必须完全不调用 protect()。
// 失效场景：在 writesToDisk=false 时仍无条件 protect，macOS/Linux 上会把明文
// 密码 fork 进系统钥匙串。spy 后端把这次调用变成可断言的失败。
void ConfigTest::secretIsNotProtectedWhenRememberUnchecked()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const bool oldKeep = appConfig.data().getUserLoginInfo().keepPasswd;
    const QString oldPass = appConfig.data().getUserLoginInfo().passwd;

    g_countingSecretCodec.protectCalls = 0;
    {
        ScopedCodec codec(&g_countingSecretCodec);
        core::ConfigStore store;
        store.setValue(core::kLoginKeepPasswd, false);
        store.setValue(core::kLoginPasswd, QStringLiteral("plain-login-pass"));

        // 写入口判定不落盘：protect() 一次都不该被调用。
        QCOMPARE(g_countingSecretCodec.protectCalls, 0);
        // 明文仍同步到模型，本次登录照常可用。
        QCOMPARE(appConfig.data().getUserLoginInfo().passwd, QStringLiteral("plain-login-pass"));
        QSettings raw;
        raw.sync();
        QVERIFY2(!raw.contains(QString::fromLatin1(core::kLoginPasswd)),
                 "unchecked remember must not reach disk at all");
    }

    // 勾选后同一个写入口必须重新调用 protect（证明 spy 计数确实生效）。
    {
        ScopedCodec codec(&g_countingSecretCodec);
        g_countingSecretCodec.protectCalls = 0;
        core::ConfigStore store;
        store.setValue(core::kLoginKeepPasswd, true);
        store.setValue(core::kLoginPasswd, QStringLiteral("enc-login-pass"));
        QVERIFY2(g_countingSecretCodec.protectCalls > 0,
                 "checked remember must call protect()");
    }

    // 复原单例活模型与磁盘，避免污染后续用例。
    core::ConfigStore store;
    store.setValue(core::kLoginKeepPasswd, oldKeep);
    store.setValue(core::kLoginPasswd, oldPass);
    appConfig.commitNow();
}

// protect() 期间（钥匙串嵌套事件循环）用户继续输入，后续按键重入
// setValue 把模型推进到完整值。外层 protect 返回后绝不能用首字符旧值回写
// 覆盖模型或磁盘，否则逐字输入被截断成 1 个字符。
void ConfigTest::nestedInputIsNotOverwrittenByStaleProtect()
{
    AppConfig &appConfig = AppConfig::instance();
    appConfig.commitNow();
    const QString key = QString::fromLatin1(core::kEmailNotifyAuthCode);
    const QVariant oldAuth = appConfig.data().value(key);

    g_nestedInputSecretCodec.fired = false;
    g_nestedInputSecretCodec.nestedKey = key;
    g_nestedInputSecretCodec.nestedValue = QStringLiteral("full-auth-code");
    {
        ScopedCodec codec(&g_nestedInputSecretCodec);
        core::ConfigStore store;
        // 首字符触发 protect → codec 内嵌 setValue(完整值)。
        store.setValue(key, QStringLiteral("f"));
    }
    QVERIFY2(g_nestedInputSecretCodec.fired, "nested input must have been triggered");

    // 模型与磁盘都必须是嵌套写入的完整值，而不是外层的首字符 "f"。
    QCOMPARE(appConfig.data().value(key).toString(), QStringLiteral("full-auth-code"));
    QSettings raw;
    raw.sync();
    QCOMPARE(raw.value(key).toString(), QStringLiteral("enc:full-auth-code"));

    // 复原单例活模型与磁盘。
    core::ConfigStore store;
    store.setValue(key, oldAuth);
    appConfig.commitNow();
}

// 整份提交对未变化的秘密不应重复调用凭据后端 protect（macOS/Linux 上
// 每次 protect 都是一次嵌套事件循环 + 20s 超时，反复提交会卡顿、留退出尾巴）。
void ConfigTest::unchangedSecretIsNotReProtected()
{
    const QString key = QString::fromLatin1(core::kLoginPasswd);
    {
        core::ConfigStore store;
        store.remove(key);
        store.sync();
    }

    CountingSecretCodec counting;
    ScopedCodec codec(&counting);

    ConfigData data;
    data.loginInfo.keepPasswd = true;
    data.loginInfo.passwd = QStringLiteral("hunter2");
    data.saveToStore();
    QCOMPARE(counting.protectCalls, 1);

    // 同一明文再次整份提交：命中缓存，不再触碰后端。
    data.saveToStore();
    QCOMPARE(counting.protectCalls, 1);

    // 明文变化才重新 protect。
    data.loginInfo.passwd = QStringLiteral("hunter3");
    data.saveToStore();
    QCOMPARE(counting.protectCalls, 2);
}

// 删除秘密键后必须作废 (明文→密文) 缓存。否则随后重存同一明文会命中
// 旧缓存、把已被 codec->remove() 删掉的 keychain/libsecret 标记写回磁盘。
void ConfigTest::removeInvalidatesProtectCache()
{
    const QString key = QString::fromLatin1(core::kLoginPasswd);
    {
        core::ConfigStore store;
        store.remove(key);
        store.sync();
    }
    rememberCredentials();

    RemoveRewriteSecretCodec codec;
    ScopedCodec scoped(&codec);
    core::ConfigStore store;
    store.setValue(key, QStringLiteral("reuse-me"));
    QCOMPARE(codec.protectCalls, 1);

    // 同一明文重存：命中缓存，不重复 protect。
    store.setValue(key, QStringLiteral("reuse-me"));
    QCOMPARE(codec.protectCalls, 1);

    // 删除后端条目后，缓存必须失效；再存同一明文必须重新 protect。
    store.remove(key);
    QCOMPARE(codec.removeCalls, 1);
    store.setValue(key, QStringLiteral("reuse-me"));
    QCOMPARE(codec.protectCalls, 2);
}

// codec->remove() 在 macOS/Linux 会跑嵌套事件循环；期间用户重新输入同键
// 时（revision 变化），删除必须按"最后意图"作废，不能删盘或把模型退回默认值。
void ConfigTest::removeYieldsToNestedRewrite()
{
    const QString key = QString::fromLatin1(core::kLoginPasswd);
    AppConfig &appConfig = AppConfig::instance();
    Q_UNUSED(appConfig)
    rememberCredentials();

    RemoveRewriteSecretCodec codec;
    codec.rewriteKey = key;
    codec.rewritePlain = QStringLiteral("new-value-from-nested-loop");
    codec.rewriteOnce = true;
    ScopedCodec scoped(&codec);

    core::ConfigStore store;
    store.setValue(key, QStringLiteral("old-value"));
    store.remove(key);

    // 嵌套循环里重新写入的新值必须留下来，而不是被删除退回默认。
    QCOMPARE(codec.removeCalls, 1);
    QVERIFY(codec.rewritten);
    {
        core::ConfigStore::ConfigWriteGuard guard;
        const QVariant live = store.value(key);
        QCOMPARE(live.toString(), QStringLiteral("new-value-from-nested-loop"));
    }
    QVERIFY(store.contains(key));
}

// 静音车厢席位偏好：落盘值必须原样往返，且越界值夹回默认（不表态）。
void ConfigTest::silentCarModeRoundTripsAndClamps()
{
    core::ConfigStore store;
    store.setValue(core::kGrabSettingSilentCarMode, int(ESILENTCARPREFER));
    store.sync();

    ConfigData data;
    data.loadFromStore();
    QCOMPARE(data.grabSetting.silentCarMode, ESILENTCARPREFER);

    // 单键写立即更新模型，不需要经过磁盘反推。
    data.setValue(QString::fromLatin1(core::kGrabSettingSilentCarMode), int(ESILENTCARAVOID));
    QCOMPARE(data.grabSetting.silentCarMode, ESILENTCARAVOID);

    // 手改配置写出的越界值不能让下单参数变成官网不认识的取值。
    store.setValue(QString::fromLatin1(core::kGrabSettingSilentCarMode), 99);
    store.sync();
    ConfigData broken;
    broken.loadFromStore();
    QCOMPARE(broken.grabSetting.silentCarMode, ESILENTCARNONE);

    // 负值同样回落默认。
    store.setValue(QString::fromLatin1(core::kGrabSettingSilentCarMode), -1);
    store.sync();
    ConfigData negative;
    negative.loadFromStore();
    QCOMPARE(negative.grabSetting.silentCarMode, ESILENTCARNONE);
}

// 三种偏好必须映射成官网 quitecar 单选组的真实取值。
// 依据官网确认订单页：value="J"（优先分配）、value="F"（不分配），
// 两个都不勾时页面脚本兜底成 "0"。
void ConfigTest::silentCarModeMapsToWebsiteValues()
{
    QCOMPARE(core::silentCarIsJyValue(ESILENTCARNONE), QStringLiteral("0"));
    QCOMPARE(core::silentCarIsJyValue(ESILENTCARPREFER), QStringLiteral("J"));
    QCOMPARE(core::silentCarIsJyValue(ESILENTCARAVOID), QStringLiteral("F"));

    // 越界枚举按"不表态"处理：宁可少一个偏好，也不能让服务端拒掉整单。
    QCOMPARE(core::silentCarIsJyValue(static_cast<SILENTCARMODEE>(42)), QStringLiteral("0"));
    QCOMPARE(core::silentCarIsJyValue(static_cast<SILENTCARMODEE>(-1)), QStringLiteral("0"));
}

// 定时抢票优化：1/2 与 1/4 RTT 落盘值往返，越界值夹回默认（不提前）。
void ConfigTest::fixedTimeOptimizeRoundTripsAndClamps()
{
    core::ConfigStore store;
    store.setValue(core::kGrabSettingFixedTimeOptimize, int(EGRABTIMEOPTIMIZEHALFRTT));
    store.sync();
    ConfigData data;
    data.loadFromStore();
    QCOMPARE(data.grabSetting.fixedTimeOptimize, EGRABTIMEOPTIMIZEHALFRTT);

    data.setValue(QString::fromLatin1(core::kGrabSettingFixedTimeOptimize),
                  int(EGRABTIMEOPTIMIZEQUARTERRTT));
    QCOMPARE(data.grabSetting.fixedTimeOptimize, EGRABTIMEOPTIMIZEQUARTERRTT);

    store.setValue(core::kGrabSettingFixedTimeOptimize, 99);
    store.sync();
    ConfigData broken;
    broken.loadFromStore();
    QCOMPARE(broken.grabSetting.fixedTimeOptimize, EGRABTIMEOPTIMIZENONE);

    store.setValue(core::kGrabSettingFixedTimeOptimize, -1);
    store.sync();
    ConfigData negative;
    negative.loadFromStore();
    QCOMPARE(negative.grabSetting.fixedTimeOptimize, EGRABTIMEOPTIMIZENONE);
}

// 「文件 → 清除配置」：清除返回时就必须落盘，不能等 300ms 去抖或退出提交，
// 否则用户点完直接关窗/重启时旧值仍在。
void ConfigTest::clearAllIsPersistedImmediately()
{
    core::ConfigService service;
    AppConfig::instance().commitNow();
    service.setValue(core::kGrabSettingFastSubmit, true);
    service.setValue(core::kMainWindowGeometry, QByteArray("geom"));
    AppConfig::instance().commitNow();

    core::ConfigStore disk;
    disk.sync();
    QVERIFY(disk.contains(core::kGrabSettingFastSubmit));
    QVERIFY(disk.contains(core::kMainWindowGeometry));

    QVERIFY(service.clearAll());

    core::ConfigStore diskAfter;
    diskAfter.sync();
    QVERIFY(!diskAfter.contains(core::kGrabSettingFastSubmit));
    QVERIFY(!diskAfter.contains(core::kMainWindowGeometry));
}

// 「文件 → 清除配置」：清除后即使再经历一次退出时的整份提交，磁盘也不得把旧值写回来。
void ConfigTest::clearAllSurvivesFinalCommit()
{
    core::ConfigService service;
    AppConfig::instance().commitNow();

    service.setValue(core::kLoginKeepPasswd, true);
    service.setValue(core::kLoginUsername, QStringLiteral("someone"));
    service.setValue(core::kGrabSettingFastSubmit, true);
    service.setValue(core::kLoginPasswd, QStringLiteral("secret-pass"));
    service.setValue(core::kMainWindowGeometry, QByteArray("geom"));
    // 候补日期是动态默认键（默认=当天）：只有偏离默认值才会落盘，不能用写死的
    // 日期——用例在"默认日期当天"运行时会被整份提交当默认跳过。取后天保证 ≠ 当天。
    const QString extraDate = QDate::currentDate().addDays(2).toString(QStringLiteral("yyyy-MM-dd"));
    service.setValue(core::kCandidateSettingExtraDate, extraDate);
    AppConfig::instance().commitNow();

    core::ConfigStore disk;
    disk.sync();
    QVERIFY(disk.contains(core::kLoginUsername));
    QVERIFY(disk.contains(core::kGrabSettingFastSubmit));
    QVERIFY(disk.contains(core::kLoginPasswd));
    QVERIFY(disk.contains(core::kMainWindowGeometry));
    QVERIFY(disk.contains(core::kCandidateSettingExtraDate));

    QVERIFY(service.clearAll());
    // 模拟退出：AppRuntime::run() 在最后会再整份提交一次。
    AppConfig::instance().commitNow();

    disk.sync();
    QVERIFY2(!disk.contains(core::kLoginUsername), "login username resurrected");
    QVERIFY2(!disk.contains(core::kGrabSettingFastSubmit), "fast submit resurrected");
    QVERIFY2(!disk.contains(core::kLoginPasswd), "password resurrected");
    QVERIFY2(!disk.contains(core::kMainWindowGeometry), "window geometry resurrected");
    QVERIFY2(!disk.contains(core::kCandidateSettingExtraDate), "extra date resurrected");
    QCOMPARE(service.value(core::kLoginUsername).toString(), QString());
    QCOMPARE(service.value(core::kGrabSettingFastSubmit).toBool(), false);
}

// clearAll() 只能按本应用自己的存储域判断是否清空：QSettings 的回退域（macOS 的
// 全局偏好域、Windows 的 HKLM、IniFormat 的系统级 ini）会被 allKeys() 合并进来，
// 但 clear() 只作用于本应用的域。失效场景：macOS CI 机器全局域自带 46 个键，
// clear() 已把本应用键删干净，allKeys() 却仍非空 → clearAll() 误报「存储不可写」
// 返回 false，主窗口不置 m_configCleared，退出时又把 UI 偏好写回磁盘。
// 这里用 IniFormat 的 SystemScope 充当回退域复现该判定。
void ConfigTest::clearAllIgnoresFallbackDomainKeys()
{
    const QString defaultSystemRoot = QDir::cleanPath(
        QFileInfo(QSettings(QSettings::IniFormat, QSettings::SystemScope,
                            QStringLiteral("yuny-test"), QStringLiteral("config-test"))
                      .fileName())
            .absolutePath()
        + QStringLiteral("/.."));
    const QString systemRoot = m_dir.path() + QStringLiteral("/fallback-system");
    QVERIFY(QDir().mkpath(systemRoot));
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, systemRoot);

    // 回退域里放一个与 schema 同名的键，模拟全局/系统域里与清除无关的残留键。
    {
        QSettings fallback(QSettings::IniFormat, QSettings::SystemScope,
                           QStringLiteral("yuny-test"), QStringLiteral("config-test"));
        fallback.setValue(core::kMainWindowGeometry, QByteArray("foreign"));
        fallback.sync();
        QVERIFY(fallback.allKeys().contains(core::kMainWindowGeometry));
    }

    core::ConfigService service;
    AppConfig::instance().commitNow();
    service.setValue(core::kMainWindowGeometry, QByteArray("geom"));
    service.setValue(core::kGrabSettingFastSubmit, true);
    AppConfig::instance().commitNow();

    QVERIFY2(service.clearAll(), "clearAll must judge its own domain, not fallback domains");
    QCOMPARE(service.value(core::kMainWindowGeometry).toByteArray(), QByteArray());

    // 回退域里的键既不被清除，也不应被本应用的配置读取看见。
    QSettings fallbackAfter(QSettings::IniFormat, QSettings::SystemScope,
                            QStringLiteral("yuny-test"), QStringLiteral("config-test"));
    QCOMPARE(fallbackAfter.value(core::kMainWindowGeometry).toByteArray(),
             QByteArray("foreign"));
    QVERIFY(!service.contains(core::kMainWindowGeometry));

    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, defaultSystemRoot);
}

QTEST_GUILESS_MAIN(ConfigTest)

#include "tst_config.moc"
