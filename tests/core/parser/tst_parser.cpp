#include <QtTest>
#include <QFile>
#include <QTextStream>

#include "core/protocol/ticketqueryresult.h"
#include "core/protocol/traininfoparser.h"
#include "core/domain/data_types.h"

class TrainInfoParserTest : public QObject
{
    Q_OBJECT

private slots:
    void parsesFixture();
    void rejectsShortRecord();
    void filtersByOptions();
    void parsesQueryEnvelope();

private:
    static QString readFixture(const QString &name);
};

QString TrainInfoParserTest::readFixture(const QString &name)
{
    // QFINDTESTDATA 按测试源文件位置查找，不依赖构建目录下的当前工作目录。
    const QString path = QFINDTESTDATA(QStringLiteral("../../fixtures/%1").arg(name));
    if (path.isEmpty()) {
        return QString();
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString();
    }
    QTextStream stream(&file);
    return stream.readLine();
}

void TrainInfoParserTest::parsesFixture()
{
    QStringList fields = TrainInfoParser::parse(readFixture("ticket_normal.txt"));
    QVERIFY(fields.size() >= ETRAININFOMAX);
    QCOMPARE(fields[ESTATIONTRAINCODE], QStringLiteral("G101"));
    QCOMPARE(fields[ECANWEBBUY], QStringLiteral("Y"));
}

void TrainInfoParserTest::rejectsShortRecord()
{
    TrainInfoParseOptions options;
    options.minimumFields = ETRAININFOMAX;
    QVERIFY(!TrainInfoParser::isValid(
                QStringList() << QStringLiteral("G101"),
                options));
}

void TrainInfoParserTest::filtersByOptions()
{
    QStringList fields = TrainInfoParser::parse(readFixture("ticket_normal.txt"));

    TrainInfoParseOptions options;
    options.minimumFields = ETRAININFOMAX;
    options.requireSecret = true;
    options.requireTrainCode = true;
    options.requireBookable = true;
    QVERIFY(TrainInfoParser::isValid(fields, options));

    fields[ECANWEBBUY].clear();
    QVERIFY(!TrainInfoParser::isValid(fields, options));
}

void TrainInfoParserTest::parsesQueryEnvelope()
{
    QVariantMap payload;
    QVariantMap stations;
    stations.insert(QStringLiteral("BJP"), QStringLiteral("北京南"));
    payload.insert(QStringLiteral("map"), stations);
    QVariantList rawList;
    rawList << readFixture("ticket_normal.txt");
    payload.insert(QStringLiteral("result"), rawList);

    const core::TicketQueryResult result = core::TicketQueryResult::parse(payload);
    QCOMPARE(result.stationMap.size(), 1);
    QCOMPARE(result.stationMap.value(QStringLiteral("BJP")), QStringLiteral("北京南"));
    QCOMPARE(result.trains.size(), 1);
    QCOMPARE(result.trains.first()[ESTATIONTRAINCODE], QStringLiteral("G101"));

    // 缺 map 或缺 result 时整体视为空结果，不再往下解析。
    QVERIFY(core::TicketQueryResult::parse(QVariantMap()).isEmpty());
    QVariantMap noStations;
    noStations.insert(QStringLiteral("result"), rawList);
    QVERIFY(core::TicketQueryResult::parse(noStations).isEmpty());
}

QTEST_APPLESS_MAIN(TrainInfoParserTest)

#include "tst_parser.moc"
