#include <QtTest>

#include "core/domain/train_description.h"
#include "core/domain/station_directory.h"

class TrainDescriptionTest : public QObject
{
    Q_OBJECT

private slots:
    void shortLabelHasClosingBracket();
    void longLabelAppendsTimes();
    void missingStationFallsBackToTrainCode();
    void matchPrefixFitsTimedLabel();
    void parseStationDirectorySplitsRecords();
};

// 车次描述是"已选车次"配置与冻结车次表的 key，格式必须稳定。
void TrainDescriptionTest::shortLabelHasClosingBracket()
{
    QCOMPARE(core::trainLabel(QStringLiteral("G1"), QStringLiteral("北京南"), QStringLiteral("上海虹桥")),
             QStringLiteral("G1 (北京南 上海虹桥)"));
}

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

void TrainDescriptionTest::missingStationFallsBackToTrainCode()
{
    QCOMPARE(core::trainLabel(QStringLiteral("G1"), QString(), QStringLiteral("上海虹桥")),
             QStringLiteral("G1"));
}

// 预订按钮点下去没反应：短标签拿去和长标签做前缀匹配，卡在 ')' 上永远匹配不到。
void TrainDescriptionTest::matchPrefixFitsTimedLabel()
{
    const QString shortLabel = core::trainLabel(QStringLiteral("G1"),
                                                QStringLiteral("北京南"),
                                                QStringLiteral("上海虹桥"));
    const QString timedLabel = core::trainLabelWithTime(QStringLiteral("G1"),
                                                        QStringLiteral("北京南"),
                                                        QStringLiteral("上海虹桥"),
                                                        QStringLiteral("08:00"),
                                                        QStringLiteral("12:30"),
                                                        QStringLiteral("04:30"));
    QVERIFY(!timedLabel.startsWith(shortLabel + QLatin1Char(' ')));   // 缺陷形态
    QVERIFY(timedLabel.startsWith(core::trainLabelMatchPrefix(shortLabel)));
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

QTEST_APPLESS_MAIN(TrainDescriptionTest)

#include "tst_train_description.moc"
