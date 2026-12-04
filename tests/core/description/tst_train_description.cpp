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
    void choiceEmbedsSelectionKeyInDisplayText();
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

// 展示文本必须以选择键的公共部分开头。
// 界面按"键"定位车次（不再从展示文本反解析），这个不变量保证
// 用户勾选的车次与选车算法看到的是同一趟车：以前界面把展示文本按空格切开
// 拼键，右括号被吃掉，两个键永远不相等。
void TrainDescriptionTest::choiceEmbedsSelectionKeyInDisplayText()
{
    core::TrainChoice choice;
    choice.code = QStringLiteral("G1");
    choice.from = QStringLiteral("北京南");
    choice.to = QStringLiteral("上海虹桥");
    choice.startTime = QStringLiteral("08:00");
    choice.arriveTime = QStringLiteral("12:30");
    choice.duration = QStringLiteral("04:30");

    QCOMPARE(choice.label(), QStringLiteral("G1 (北京南 上海虹桥)"));
    QCOMPARE(choice.displayLabel(), QStringLiteral("G1 (北京南 上海虹桥 08:00-12:30 04:30)"));
    QCOMPARE(core::trainLabelBody(choice.code, choice.from, choice.to),
             QStringLiteral("G1 (北京南 上海虹桥"));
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

QTEST_APPLESS_MAIN(TrainDescriptionTest)

#include "tst_train_description.moc"
