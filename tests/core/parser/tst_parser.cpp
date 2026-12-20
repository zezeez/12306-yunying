#include <QtTest>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QIODevice>

#include "core/protocol/ticketqueryresult.h"
#include "core/protocol/traininfoparser.h"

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

    // 专用 JSON 路径与通用 QVariantMap 路径必须等价：同一份 data 节点解析出
    // 相同的站名表与车次行。这正是余票查询走 parseDocument 的正确性依据。
    QJsonObject dataNode;
    QJsonObject stationNode;
    stationNode.insert(QStringLiteral("BJP"), QStringLiteral("北京南"));
    dataNode.insert(QStringLiteral("map"), stationNode);
    QJsonArray resultNode;
    resultNode.append(readFixture("ticket_normal.txt"));
    dataNode.insert(QStringLiteral("result"), resultNode);
    QJsonObject envelope;
    envelope.insert(QStringLiteral("status"), true);
    envelope.insert(QStringLiteral("data"), dataNode);

    const core::TicketQueryResult fromDoc =
        core::TicketQueryResult::parseDocument(QJsonDocument(envelope));
    QCOMPARE(fromDoc.stationMap.size(), result.stationMap.size());
    QCOMPARE(fromDoc.stationMap.value(QStringLiteral("BJP")), QStringLiteral("北京南"));
    QCOMPARE(fromDoc.trains.size(), result.trains.size());
    QCOMPARE(fromDoc.trains.first()[ESTATIONTRAINCODE], QStringLiteral("G101"));
    QCOMPARE(fromDoc.trains.first()[ESTATIONTRAINCODE], result.trains.first()[ESTATIONTRAINCODE]);
}

QTEST_APPLESS_MAIN(TrainInfoParserTest)

#include "tst_parser.moc"
