#include <QCoreApplication>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

#include "app/presentation/station_completion_index.h"
#include "app/presentation/station_usage_store.h"
#include "core/domain/station_directory.h"

namespace {

const char kBeijing[] = "e58c97e4baac";
const char kBeijingSouth[] = "e58c97e4baace58d97";
const char kShanghai[] = "e4b88ae6b5b7";
const char kBeiliu[] = "e58c97e6b581";

StationDirectory sampleDirectory()
{
    StationDirectory dir;
    dir.entries.append(StationEntry{QByteArray::fromHex(kBeijing), "BJP", "beijing", "bj"});
    dir.entries.append(StationEntry{QByteArray::fromHex(kBeijingSouth), "VNP", "beijingnan", "bjn"});
    dir.entries.append(StationEntry{QByteArray::fromHex(kShanghai), "SHH", "shanghai", "sh"});
    dir.entries.append(StationEntry{QByteArray::fromHex(kBeiliu), "BLU", "beiliu", "bl"});
    return dir;
}

} // namespace

class CompleterTest : public QObject
{
    Q_OBJECT

private slots:
    void fullPinyinPrefix();
    void simplePinyinPrefix();
    void chineseNamePrefix();
    void uppercasePinyin();
    void noDuplicateCandidates();
    void emptyPrefixReturnsNothing();
    void resultIsCapped();
    void rebuiltIndexSeesNewEntries();
    void hotStationRanksFirst();
    void usageCanOutrankHot();
    void candidateExposesWeight();
    void displayMapsToStationName();
    void usageStorePersistsAndReloads();
    void usageStoreRecordDoesNotFlushImmediately();
    void usageStoreEvictsLeastRecentlyUsed();
    void usageStoreClearRemovesPersistedEntries();
};

void CompleterTest::fullPinyinPrefix()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    const QStringList result = index->complete("bei");
    QCOMPARE(result.size(), 3);
    QVERIFY(result.contains(QStringLiteral("北京 beijing")));
    QVERIFY(result.contains(QStringLiteral("北京南 beijingnan")));
    QVERIFY(result.contains(QStringLiteral("北流 beiliu")));
}

void CompleterTest::simplePinyinPrefix()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    const QStringList result = index->complete("bjn");
    QCOMPARE(result.size(), 1);
    QCOMPARE(result.first(), QStringLiteral("北京南 beijingnan"));
}

void CompleterTest::chineseNamePrefix()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    const QStringList result = index->complete(QByteArray::fromHex(kBeijing));
    QCOMPARE(result.size(), 2);
}

void CompleterTest::uppercasePinyin()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    QCOMPARE(index->complete("BJ"), index->complete("bj"));
}

void CompleterTest::noDuplicateCandidates()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    const QStringList result = index->complete("bei");
    QCOMPARE(result.size(), 3);
    QCOMPARE(QSet<QString>(result.cbegin(), result.cend()).size(), 3);
}

void CompleterTest::emptyPrefixReturnsNothing()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    QVERIFY(index->complete("").isEmpty());
}

void CompleterTest::resultIsCapped()
{
    StationDirectory dir;
    for (int i = 0; i < 60; ++i) {
        const QByteArray suffix = QByteArray::number(i);
        dir.entries.append(StationEntry{QByteArray::number(i), "",
                                        QByteArray("test") + suffix,
                                        QByteArray("t") + suffix});
    }
    const auto index = StationCompletionIndex::build(dir);
    QCOMPARE(index->complete("test").size(), 50);
}

void CompleterTest::rebuiltIndexSeesNewEntries()
{
    const auto before = StationCompletionIndex::build(sampleDirectory());
    QCOMPARE(before->complete("sh").size(), 1);

    StationDirectory dir = sampleDirectory();
    dir.entries.append(StationEntry{QByteArray::fromHex("e6b5b7e58fa3"), "HAH", "haikou", "hk"});
    const auto after = StationCompletionIndex::build(dir);
    QCOMPARE(after->complete("hk").size(), 1);
}

void CompleterTest::hotStationRanksFirst()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    const QStringList result = index->complete("bei");
    QCOMPARE(result.first(), QStringLiteral("北京 beijing"));
    QCOMPARE(result.at(1), QStringLiteral("北京南 beijingnan"));
    QCOMPARE(result.last(), QStringLiteral("北流 beiliu"));
}

void CompleterTest::usageCanOutrankHot()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    QHash<QByteArray, int> usage;
    usage.insert(QByteArray::fromHex(kBeiliu), 30);
    index->applyUsage(usage);
    QCOMPARE(index->complete("bei").constFirst(), QStringLiteral("北流 beiliu"));
}

void CompleterTest::candidateExposesWeight()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    const QVector<StationCompletionCandidate> candidates = index->candidates("bei");
    QCOMPARE(candidates.size(), 3);
    QCOMPARE(candidates.at(0).name, QByteArray::fromHex(kBeijing));
    QCOMPARE(candidates.at(0).weight, 100);
    QCOMPARE(candidates.at(1).weight, 90);
    QCOMPARE(candidates.at(2).weight, 0);

    QHash<QByteArray, int> usage;
    usage.insert(QByteArray::fromHex(kBeiliu), 3);
    index->applyUsage(usage);
    QCOMPARE(index->candidates("bei").at(2).weight, 15);
}

void CompleterTest::displayMapsToStationName()
{
    const auto index = StationCompletionIndex::build(sampleDirectory());
    QCOMPARE(index->nameOf(QStringLiteral("北京 beijing")), QByteArray::fromHex(kBeijing));
    QVERIFY(index->nameOf(QStringLiteral("不存在 xyz")).isEmpty());
}

void CompleterTest::usageStorePersistsAndReloads()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath(QStringLiteral("usage.ini"));
    const QByteArray beijing = QByteArray::fromHex(kBeijing);
    const QByteArray shanghai = QByteArray::fromHex(kShanghai);

    {
        StationUsageStore store(path);
        store.record(beijing);
        store.record(beijing);
        store.record(shanghai);
        store.record(QByteArray());
        QCOMPARE(store.usage().value(beijing), 2);
        QCOMPARE(store.usage().value(shanghai), 1);
        QCOMPARE(store.usage().size(), 2);
        store.commitNow();
    }

    StationUsageStore reloaded(path);
    QCOMPARE(reloaded.usage().value(beijing), 2);
    QCOMPARE(reloaded.usage().value(shanghai), 1);

    const auto index = StationCompletionIndex::build(sampleDirectory(), reloaded.usage());
    QCOMPARE(index->candidates("bei").at(0).weight, 110);
    QCOMPARE(index->candidates("sh").at(0).weight, 105);
}

void CompleterTest::usageStoreRecordDoesNotFlushImmediately()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath(QStringLiteral("lazy.ini"));
    const QByteArray beijing = QByteArray::fromHex(kBeijing);
    {
        StationUsageStore store(path);
        store.record(beijing);
        // 去抖路径：record 只改内存，不在这里做全表序列化与 sync。
        QVERIFY(!QFile::exists(path));
        store.commitNow();
        QVERIFY(QFile::exists(path));
    }
    StationUsageStore reloaded(path);
    QCOMPARE(reloaded.usage().value(beijing), 1);
}

void CompleterTest::usageStoreEvictsLeastRecentlyUsed()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath(QStringLiteral("lru.ini"));
    QByteArray oldest;
    QByteArray kept;
    {
        StationUsageStore store(path);
        for (int i = 0; i <= StationUsageStore::kMaxEntries; ++i) {
            const QByteArray name = QByteArray("station-") + QByteArray::number(i);
            if (i == 0) {
                oldest = name;
            }
            if (i == 1) {
                kept = name;
            }
            store.record(name);
        }
        // 再访问一次，让第二个站名变成最近使用，它不该被淘汰。
        store.record(kept);
        QCOMPARE(store.usage().size(), StationUsageStore::kMaxEntries);
        QVERIFY(!store.usage().contains(oldest));
        QVERIFY(store.usage().contains(kept));
        QCOMPARE(store.usage().value(kept), 2);
        store.commitNow();
    }
    StationUsageStore reloaded(path);
    QCOMPARE(reloaded.usage().size(), StationUsageStore::kMaxEntries);
    QVERIFY(!reloaded.usage().contains(oldest));
    QVERIFY(reloaded.usage().contains(kept));
}

void CompleterTest::usageStoreClearRemovesPersistedEntries()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath(QStringLiteral("clear.ini"));
    const QByteArray beijing = QByteArray::fromHex(kBeijing);
    {
        StationUsageStore store(path);
        store.record(beijing);
        store.commitNow();
        QVERIFY(!store.usage().isEmpty());
        // 模拟「清除配置」：内存与磁盘条目一并清掉，析构兜底不得写回。
        store.clear();
        QVERIFY(store.usage().isEmpty());
    }
    StationUsageStore reloaded(path);
    QVERIFY(reloaded.usage().isEmpty());
    QSettings raw(path, QSettings::IniFormat);
    QVERIFY(!raw.contains(QStringLiteral("stationUsage")));
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    CompleterTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_completer.moc"
