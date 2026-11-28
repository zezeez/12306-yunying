#include <QtTest>

#include "core/domain/train_description.h"

class TrainDescriptionTest : public QObject
{
    Q_OBJECT

private slots:
    void shortLabelHasClosingBracket();
    void longLabelAppendsTimes();
    void missingStationFallsBackToTrainCode();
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

QTEST_APPLESS_MAIN(TrainDescriptionTest)

#include "tst_train_description.moc"
