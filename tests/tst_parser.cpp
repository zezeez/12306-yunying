#include <QtTest>
#include <QFile>
#include <QTextStream>

#include "core/protocol/traininfoparser.h"
#include "core/domain/data_types.h"

class TrainInfoParserTest : public QObject
{
    Q_OBJECT

private slots:
    void parsesFixture();
    void rejectsShortRecord();
    void filtersByOptions();

private:
    static QString readFixture(const QString &name);
};

QString TrainInfoParserTest::readFixture(const QString &name)
{
    // QFINDTESTDATA 按测试源文件位置查找，不依赖构建目录下的当前工作目录。
    const QString path = QFINDTESTDATA(QStringLiteral("fixtures/%1").arg(name));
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

QTEST_APPLESS_MAIN(TrainInfoParserTest)

#include "tst_parser.moc"
