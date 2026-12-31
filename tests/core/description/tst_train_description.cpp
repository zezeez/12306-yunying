#include <QtTest>

#include <QDebug>
#include <QSet>

#include "core/domain/train_description.h"
#include "core/domain/train_identify_key.h"
#include "core/domain/station_directory.h"

class TrainDescriptionTest : public QObject
{
    Q_OBJECT

private slots:
    void selectionKeyCarriesThreeFields();
    void selectionKeyKeepsRawStationNames();
    void selectionKeyEqualityIsFieldWise();
    void selectionKeyHashesMatchEquality();
    void selectionKeyOrdersDeterministically();
    void selectionKeyDebugOutputShowsFields();
    void longLabelAppendsTimes();
    void missingStationFallsBackToTrainCode();
    void choiceEmbedsSelectionKeyInDisplayText();
    void parseStationDirectorySplitsRecords();
    void stationCodeDistinguishesDirectoryNotReadyFromMissing();
    void stationCodeResolvesKnownName();
};

// 车次身份是结构化的：三个字段各自独立，相等性由字段比较得出。
// 失效场景：它是一个拼出来的串，任何一处拼接格式对不上，
// 用户勾选的车次对选车算法就完全不可见。
void TrainDescriptionTest::selectionKeyCarriesThreeFields()
{
    const core::TrainIdentifyKey key =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));

    QCOMPARE(key.trainCode(), QStringLiteral("G1"));
    QCOMPARE(key.fromStationName(), QStringLiteral("北京南"));
    QCOMPARE(key.toStationName(), QStringLiteral("上海虹桥"));
    QVERIFY(!key.isEmpty());
}

// 站名原样进键：既不带展示文本的括号，也不会被空格切开。
// 中间站查询直接拿这两个字段去查站码，任何装饰都会让查表落空——
// 失效场景：它拿到的是 "上海虹桥)"（带右括号），查不到站码，查询参数里
// to_station_telecode 是空的。
void TrainDescriptionTest::selectionKeyKeepsRawStationNames()
{
    const core::TrainIdentifyKey key =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));

    QCOMPARE(key.fromStationName(), QStringLiteral("北京南"));
    QCOMPARE(key.toStationName(), QStringLiteral("上海虹桥"));
    QVERIFY(!key.fromStationName().contains(QLatin1Char('(')));
    QVERIFY(!key.toStationName().contains(QLatin1Char(')')));
    QVERIFY(!key.fromStationName().contains(QLatin1Char(' ')));
    QVERIFY(!key.toStationName().contains(QLatin1Char(' ')));
}

// 相等性只看字段：站名不同就是不同的车次，车次号相同也一样。
void TrainDescriptionTest::selectionKeyEqualityIsFieldWise()
{
    const core::TrainIdentifyKey g1 =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey sameG1 =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g1OtherTo =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海西"));
    const core::TrainIdentifyKey g2 =
        core::trainLabel(QStringLiteral("G2"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));

    QVERIFY(g1 == sameG1);
    QVERIFY(!(g1 != sameG1));
    QVERIFY(g1 != g1OtherTo);
    QVERIFY(g1 != g2);
}

// 哈希与相等性一致：集合里放两次同一趟车只有一条。
void TrainDescriptionTest::selectionKeyHashesMatchEquality()
{
    const core::TrainIdentifyKey g1 =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey sameG1 =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g2 =
        core::trainLabel(QStringLiteral("G2"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));

    QSet<core::TrainIdentifyKey> keys;
    keys.insert(g1);
    keys.insert(sameG1);
    keys.insert(g2);
    QCOMPARE(keys.size(), 2);
    QVERIFY(keys.contains(g1));
    QVERIFY(keys.contains(g2));
}

// 排序稳定：同一趟车永远落在同一个位置（QMap 的键要求）。
void TrainDescriptionTest::selectionKeyOrdersDeterministically()
{
    const core::TrainIdentifyKey g1 =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g2 =
        core::trainLabel(QStringLiteral("G2"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));

    QVERIFY(g1 < g2);
    QVERIFY(!(g2 < g1));
    QVERIFY(!(g1 < g1));
}

// QCOMPARE 失败时要能看出差在哪：键必须能被打印出来。
void TrainDescriptionTest::selectionKeyDebugOutputShowsFields()
{
    const core::TrainIdentifyKey key =
        core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    // QDebug 的输出走 QString 文本流：中文站名要能原样进入结果。
    const QString text = QDebug::toString(key);
    QVERIFY2(text.contains(QStringLiteral("G1")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("北京南")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("上海虹桥")), qPrintable(text));
}

// 展示文本与身份是分开的：文本可以随时改，键不会。
void TrainDescriptionTest::longLabelAppendsTimes()
{
    QCOMPARE(core::trainLabelWithTime(QStringLiteral("G1"),
                                      QStringLiteral("北京南"),
                                      QStringLiteral("上海虹桥"),
                                      QStringLiteral("08:00"),
                                      QStringLiteral("12:30"),
                                      QStringLiteral("04:30")),
             QStringLiteral("G1 (北京南 上海虹桥 08:00-12:30 04:30)"));
}

// 站点信息缺失时，展示文本只保留车次号；身份仍如实带着空的站名字段。
void TrainDescriptionTest::missingStationFallsBackToTrainCode()
{
    const core::TrainIdentifyKey key =
        core::trainLabel(QStringLiteral("G1"), QString(), QStringLiteral("上海虹桥"));
    QCOMPARE(key.trainCode(), QStringLiteral("G1"));
    QVERIFY(key.fromStationName().isEmpty());
    QCOMPARE(core::trainKeyText(key), QStringLiteral("G1"));
}

// 展示文本以身份的可读文本开头；两者由同一组字段生成。
void TrainDescriptionTest::choiceEmbedsSelectionKeyInDisplayText()
{
    core::TrainChoice choice;
    choice.code = QStringLiteral("G1");
    choice.from = QStringLiteral("北京南");
    choice.to = QStringLiteral("上海虹桥");
    choice.startTime = QStringLiteral("08:00");
    choice.arriveTime = QStringLiteral("12:30");
    choice.duration = QStringLiteral("04:30");

    const core::TrainIdentifyKey key = choice.label();
    QCOMPARE(key.trainCode(), choice.code);
    QCOMPARE(key.fromStationName(), choice.from);
    QCOMPARE(key.toStationName(), choice.to);
    QCOMPARE(choice.displayLabel(), QStringLiteral("G1 (北京南 上海虹桥 08:00-12:30 04:30)"));
    QCOMPARE(core::trainLabelBody(choice.code, choice.from, choice.to),
             QStringLiteral("G1 (北京南 上海虹桥"));
    QCOMPARE(core::trainKeyText(key), QStringLiteral("G1 (北京南 上海虹桥)"));
    QVERIFY(choice.displayLabel().startsWith(core::trainLabelBody(choice.code, choice.from, choice.to)
                                             + QLatin1Char(' ')));
}

// 车站目录解析从 UI widget 搬进 core：字段顺序、告警条件与空表都要能回归。
void TrainDescriptionTest::parseStationDirectorySplitsRecords()
{
    const StationDirectory dir = parseStationDirectory(
        QByteArrayLiteral("@bjb|北京北|VAP|beijingbei|bjb|0|0357|北京北|||@bjd|北京东|BOP|beijingdong|bjd|1|0357|北京东|||"));

    QCOMPARE(dir.size(), 2);
    QCOMPARE(dir.codeByName.value(QStringLiteral("北京北")), QStringLiteral("VAP"));
    QCOMPARE(dir.entries.first().name, QByteArrayLiteral("北京北"));
    QCOMPARE(dir.entries.first().fullPinYin, QByteArrayLiteral("beijingbei"));
    QCOMPARE(dir.entries.at(1).simplePinYin, QByteArrayLiteral("bjd"));
    QCOMPARE(dir.codeByName.value(QStringLiteral("北京东")), QStringLiteral("BOP"));

    QVERIFY(parseStationDirectory(QByteArrayLiteral("no at sign")).isEmpty());
    QVERIFY(parseStationDirectory(QByteArray()).isEmpty());
}

// 目录异步加载：空目录时查不到不能报成"站名不存在"，否则启动期会把
// 配置里合法的站名（如广州北）误报给用户。
void TrainDescriptionTest::stationCodeDistinguishesDirectoryNotReadyFromMissing()
{
    StationDirectory empty;
    const StationCodeResolution pending = resolveStationCode(empty, QStringLiteral("广州北"));
    QCOMPARE(pending.status, StationCodeStatus::DirectoryNotReady);
    QVERIFY(pending.code.isEmpty());

    const StationDirectory dir = parseStationDirectory(
        QByteArrayLiteral("@gzb|广州北|GBQ|guangzhoubei|gzb|65|1502|广州|||"));
    QVERIFY(!dir.isEmpty());
    const StationCodeResolution missing = resolveStationCode(dir, QStringLiteral("不存在的站"));
    QCOMPARE(missing.status, StationCodeStatus::Missing);
    QVERIFY(missing.code.isEmpty());

    const StationCodeResolution emptyName = resolveStationCode(dir, QString());
    QCOMPARE(emptyName.status, StationCodeStatus::Empty);
    const StationCodeResolution emptyNamePending = resolveStationCode(empty, QString());
    QCOMPARE(emptyNamePending.status, StationCodeStatus::Empty);
}

void TrainDescriptionTest::stationCodeResolvesKnownName()
{
    const StationDirectory dir = parseStationDirectory(
        QByteArrayLiteral("@gzb|广州北|GBQ|guangzhoubei|gzb|65|1502|广州|||"));
    const StationCodeResolution found = resolveStationCode(dir, QStringLiteral("广州北"));
    QCOMPARE(found.status, StationCodeStatus::Found);
    QCOMPARE(found.code, QStringLiteral("GBQ"));
}

QTEST_APPLESS_MAIN(TrainDescriptionTest)

#include "tst_train_description.moc"
