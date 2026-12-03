#include <QtTest/QtTest>

#include <QFile>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QVariantMap>
#include <QVector>
#include <QIODevice>

#include <utility>

#include "core/selection/analysis.h"
#include "core/selection/train_row.h"
#include "core/selection/selection_context.h"
#include "core/domain/grab_setting.h"
#include "core/domain/candidate_info.h"
#include "core/domain/passenger.h"
#include "core/domain/train_description.h"
#include "core/domain/train_fields.h"
#include "core/domain/email_address.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/train_prefix.h"

// 车次/席别选择算法（src/core/selection/analysis.cpp）此前完全没有测试：
// 它决定「提交哪趟车、哪个席别、几张票、生成什么订单串」，
// 选错只会表现为抢票失败或下错单，类型系统一点忙也帮不上。
// 本文件只使用 corelib 暴露的类型与回调，不碰 GUI / 网络。
namespace {

// 与 analysis.cpp 的 seatColumnIndex 同构：车次信息表里的席位列 = 枚举值 - EGGNUM。
int seatColumn(TrainInfoEnum seat)
{
    return int(seat) - int(EGGNUM);
}

QString labelFor(const QString &trainCode)
{
    return core::trainLabel(trainCode, QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
}

QList<QString> labelList(const QStringList &trainCodes)
{
    QList<QString> labels;
    for (const QString &trainCode : trainCodes) {
        labels.append(labelFor(trainCode));
    }
    return labels;
}

QSet<QString> labelSet(const QStringList &trainCodes)
{
    QSet<QString> labels;
    for (const QString &trainCode : trainCodes) {
        labels.insert(labelFor(trainCode));
    }
    return labels;
}

// 造一条 56 字段的车次记录（余票查询返回的 "|" 分隔格式）。
// 所有席位列默认 "*"（无此席别），需要时再用 setSeat 覆盖。
QStringList makeTrain(const QString &trainCode,
                      const QString &startTime = QStringLiteral("08:00"),
                      const QString &spendTime = QStringLiteral("04:00"))
{
    QStringList train;
    train.resize(int(ETRAININFOMAX));
    train[ESECRETSTR] = QStringLiteral("secret-") + trainCode;
    train[ETRAINNO] = QStringLiteral("train-no-") + trainCode;
    train[ESTATIONTRAINCODE] = trainCode;
    train[ESTARTSTATIONTELECODE] = QStringLiteral("BJP");
    train[EENDSTATIONTELECODE] = QStringLiteral("SHH");
    train[EFROMSTATIONTELECODE] = QStringLiteral("BJP");
    train[ETOSTATIONTELECODE] = QStringLiteral("SHH");
    train[ESTARTTIME] = startTime;
    train[EARRIVETIME] = QStringLiteral("12:00");
    train[ESPENDTIME] = spendTime;
    train[ECANWEBBUY] = QStringLiteral("Y");
    for (int field = int(EGGNUM); field < int(EYPEX); ++field) {
        train[field] = QStringLiteral("*");
    }
    return train;
}

void setSeat(QStringList &train, TrainInfoEnum seat, const QString &ticketText)
{
    train[int(seat)] = ticketText;
}

void markCandidateTrain(QStringList &train)
{
    train[ECANDIDATETRAINFLAG] = QStringLiteral("1");
}

core::StationCodeMap stationMap()
{
    core::StationCodeMap map;
    map.insert(QStringLiteral("BJP"), QStringLiteral("北京南"));
    map.insert(QStringLiteral("SHH"), QStringLiteral("上海虹桥"));
    return map;
}

core::Passenger makePassenger(const QString &name, const QString &passType,
                              const QString &idNo, const QString &mobile,
                              const QString &encoded)
{
    core::Passenger passenger;
    passenger.passName = name;
    passenger.passType = passType;
    passenger.passIdTypeCode = QStringLiteral("1");
    passenger.passIdNo = idNo;
    passenger.mobile = mobile;
    passenger.allEncStr = encoded;
    return passenger;
}

void configureTrainPrio(core::SelectionContext &ctx, bool sufficient, bool strictOrder,
                        bool travelTime, bool startTime)
{
    TrainPrioSetting &prio = ctx.grabSetting.trainPrio;
    prio.sufficientTicketPrio = sufficient;
    prio.strictTrainPrio = strictOrder;
    prio.travelTimeShortPrio = travelTime;
    prio.strictStartTimePrio = startTime;
    prio.preferGPrio = false;
    prio.preferDPrio = false;
    prio.preferTimeRangePrio = false;
}

void configureSeatPrio(core::SelectionContext &ctx, bool sufficient, bool strictOrder,
                       bool priceLow, bool priceHigh, bool priceLowWhenSufficient)
{
    SeatTypePrioSetting &prio = ctx.grabSetting.seatTypePrio;
    prio.sufficientSeatTypePrio = sufficient;
    prio.strictSeatTypePrio = strictOrder;
    prio.priceLowSeatTypePrio = priceLow;
    prio.priceHighSeatTypePrio = priceHigh;
    prio.priceLowSeatTypePrioWhensufficient = priceLowWhenSufficient;
}

void configureRange(core::SelectionContext &ctx, int beginHour, int beginMinute,
                    int endHour, int endMinute)
{
    TimeRange &range = ctx.grabSetting.trainPrio.timeRange;
    range.beginHour = beginHour;
    range.beginMinute = beginMinute;
    range.endHour = endHour;
    range.endMinute = endMinute;
}

TrainPrioSetting timeRangePrio(int beginHour, int beginMinute, int endHour, int endMinute)
{
    TrainPrioSetting prio;
    prio.timeRange.beginHour = beginHour;
    prio.timeRange.beginMinute = beginMinute;
    prio.timeRange.endHour = endHour;
    prio.timeRange.endMinute = endMinute;
    return prio;
}

QString joined(const QStringList &messages)
{
    return messages.join(QStringLiteral("\n"));
}

QStringList submitFields(const QString &ticketStr)
{
    // 提交串的协议：一名旅客内部字段用 %2C（编码后的逗号）分隔，
    // 旅客之间用 "_" 分隔，所以先按 "_" 拆记录，再把每条记录按 %2C 拆字段。
    QStringList fields;
    const QStringList records = ticketStr.split(QStringLiteral("_"));
    for (const QString &record : records) {
        // oldPassengerStr 每条记录末尾都带 "_"，split 后最后会多出一个空记录。
        if (record.isEmpty()) {
            continue;
        }
        fields.append(record.split(QStringLiteral("%2C")));
    }
    return fields;
}

QStringList readFixtureRecord(const QString &name)
{
    // QFINDTESTDATA 相对本测试源文件所在目录（tests/core/analysis）解析，
    // 因此 ../../fixtures 指向 tests/fixtures，与构建目录无关。
    const QString path = QFINDTESTDATA(QStringLiteral("../../fixtures/%1").arg(name));
    if (path.isEmpty()) {
        return QStringList();
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QStringList();
    }
    QTextStream stream(&file);
    return stream.readLine().split(QLatin1Char('|'));
}

core::TrainRowRequest showAllTypes()
{
    core::TrainRowRequest filter;
    filter.types = core::TrainTypeFilter::all();
    return filter;
}

}  // namespace

class AnalysisTest : public QObject
{
    Q_OBJECT

private slots:
    void seatNameMappingMatchesColumnLayout();
    void seatCatalogIsConsistent();
    void emailAddressNormalization();
    void seatSelectionIsIdempotentAndInitIsImplicit();
    void timeInRangeHonoursBothBoundaries();
    void timeInRangeSameHourUsesMinuteBounds();
    void timeInRangeDoesNotWrapAcrossMidnight();

    void strictSeatTypePrioFollowsSelectionOrder();
    void strictSeatTypePrioReportsInsufficientTickets();
    void sufficientSeatTypePrioPicksLargestThenFills();
    void priceLowSeatTypePrioOrdersByPrice();
    void priceHighSeatTypePrioOrdersByPrice();
    void priceLowWhenSufficientSubmitsWholePassengerCount();
    void priceLowWhenSufficientFallsBackToSufficient();
    void seatPriorityChainPrefersEarlierRule();

    void sufficientTicketPrioSelectsTrainWithMostTickets();
    void sufficientTicketPrioPrefersGAndFallsBack();
    void sufficientTicketPrioPrefersD();
    void sufficientTicketPrioOutranksStrictTrainPrio();
    void strictTrainPrioFollowsSelectionOrderAndPartialSubmit();
    void strictTrainPrioSkipsFrozenTrain();
    void travelTimeShortPrioSelectsShortestEligible();
    void strictStartTimePrioFiltersByCodeOrSelection();
    void preferTimeRangePrioKeepsTrainsInsideWindow();
    void preferTimeRangePrioFallsBackWhenWindowIsEmpty();
    void analysisOneTrainHonoursPartialSubmit();
    void analysisTrainEndToEndUsesStrictTrainPrio();
    void trainPrefixMappingFollowsNewNumbering();
    void analysisTrainReturnsMinusOneWhenNothingIsBookable();

    void trainRowFiltersByTrainType();
    void trainTypeFilterEmptyMeansShowEverything();
    void trainRowHonoursStartHourWindow();
    void trainRowComputesCrossDayDays();
    void trainRowMarksCandidateSeats();
    void trainRowParsesPriceAndKeepsDisplayMode();
    void trainRowRequestControlsExtrasAndBookableCount();
    void trainRowSeparatesInvalidTrainsAndStripsRemark();
    void analysisTrainSkipsFrozenTrains();
    void setAnalysisTrainReplacesTicketData();

    void generateSubmitTicketKeepsStudentPassengerType();
    void generateSubmitTicketConvertsChildPassengerType();
    void noSeatSubmitCodeFallsBackToSecondClassOrHardSeat();
    void ticketTextMappingDistinguishesSoldOutFromUnavailable();

    void mayCandidateCollectsSeatCodes();
    void mayCandidateHonoursForceCandidateAndSeatLimit();
    void mayCandidateSkipsTrainsThatAreNotEligible();

    void emptyInputIsSafe();
    void existingFixtureRecordIsSelectable();
};

// analysis.cpp:41-193 —— 席别名 <-> 车次表列号 <-> 提交码 的映射。
void AnalysisTest::seatNameMappingMatchesColumnLayout()
{
    const QList<QString> names = {QStringLiteral("二等座"), QStringLiteral("一等座"),
                                  QStringLiteral("商务座"), QStringLiteral("无座"),
                                  QStringLiteral("其他")};
    QVector<int> indices;
    QCOMPARE(seatTypeNameToTicketIndex(names, indices), 5);
    QCOMPARE(int(indices.size()), 5);
    QCOMPARE(indices[0], seatColumn(EZENUM));
    QCOMPARE(indices[1], seatColumn(EZYNUM));
    QCOMPARE(indices[2], seatColumn(ESWZNUM));
    QCOMPARE(indices[3], seatColumn(EWZNUM));
    QCOMPARE(indices[4], seatColumn(EQTNUM));
    // 列号本身也是对外契约（seatVec 里返回的就是它）。
    QCOMPARE(seatColumn(EQTNUM), 2);
    QCOMPARE(seatColumn(EZENUM), 10);
    QCOMPARE(seatColumn(ESWZNUM), 12);

    QCOMPARE(ticketIndexToSeatTypeName(seatColumn(EGGNUM)), QStringLiteral("优选一等座"));
    QCOMPARE(ticketIndexToSeatTypeName(seatColumn(ESRRBNUM)), QStringLiteral("动卧"));
    QCOMPARE(ticketIndexToSeatTypeName(int(EYPEX) - int(EGGNUM)), QStringLiteral("未知"));

    // 未知席别名被跳过，不能把后面的席别顶到错误的位置上。
    QVector<int> mixedIndices;
    const QList<QString> mixed = {QStringLiteral("不存在"), QStringLiteral("二等座")};
    QCOMPARE(seatTypeNameToTicketIndex(mixed, mixedIndices), 1);
    QCOMPARE(int(mixedIndices.size()), 1);
    QCOMPARE(mixedIndices[0], seatColumn(EZENUM));

    QCOMPARE(seatTypeNameToCode(QStringLiteral("动卧")), QChar('F'));
    QCOMPARE(seatTypeNameToCode(QStringLiteral("不存在")), QChar('0'));
    QCOMPARE(seatTypeCodeToName(QChar('F')), QStringLiteral("动卧"));
    QCOMPARE(seatTypeCodeToName(QChar('Z')), QStringLiteral("未知"));
    QCOMPARE(seatTypeNoToCode(EZENUM), QChar('O'));
    QCOMPARE(seatTypeNoToCode(EWZNUM), QChar('W'));
    QCOMPARE(seatTypeNoToCode(EGGNUM), QChar('D'));
}

// SeatTypeCatalog 是席别映射的唯一事实来源。名字、提交码、票价字母、表格列、
// 余票矩阵列号必须两两一致——上一版这些映射散在五张 QMap 和一个 seat_codes.h 里，
// 「改一处漏一处」、「高级软卧提交码写成 'A'」都是这么来的。
// 发件人地址只有一种规范表示：完整地址 local@domain（core/domain/email_address.*）。
// 设置页的简易模式只填本地部分、域名来自下拉框，历史上内存与磁盘分别存了
// "foo@163.com" 和 "foo"，互相覆盖后发件人变成 foo、被 SMTP 拒绝；再打开一次又
// 会拼成 foo@163.com@163.com。这里锁住归一化规则本身。
void AnalysisTest::emailAddressNormalization()
{
    QCOMPARE(core::normalizeEmailAddress("foo"), QString("foo"));
    QCOMPARE(core::normalizeEmailAddress("foo@163.com"), QString("foo@163.com"));
    QCOMPARE(core::normalizeEmailAddress("  foo@163.com  "), QString("foo@163.com"));
    // 重复拼接的域名要被压掉一次，而不是原样保留
    QCOMPARE(core::normalizeEmailAddress("foo@163.com@163.com"), QString("foo@163.com"));
    QCOMPARE(core::normalizeEmailAddress("foo@163.com@126.com"), QString("foo@163.com"));
    QCOMPARE(core::normalizeEmailAddress("foo@"), QString("foo"));
    QCOMPARE(core::normalizeEmailAddress(""), QString(""));

    core::EmailAddressParts parts = core::splitEmailAddress("foo@163.com@163.com");
    QCOMPARE(parts.local, QString("foo"));
    QCOMPARE(parts.domain, QString("@163.com"));
    QVERIFY(parts.hasDomain());

    parts = core::splitEmailAddress("foo");
    QCOMPARE(parts.local, QString("foo"));
    QVERIFY(!parts.hasDomain());

    // 域名带不带 '@' 都要拼成同一个结果
    QCOMPARE(core::composeEmailAddress("foo", "@163.com"), QString("foo@163.com"));
    QCOMPARE(core::composeEmailAddress("foo", "163.com"), QString("foo@163.com"));
    QCOMPARE(core::composeEmailAddress("foo", "@"), QString("foo"));
    QCOMPARE(core::composeEmailAddress("foo", ""), QString("foo"));
    // 本地部分混进完整地址时只保留第一个 '@' 之前的部分，避免再叠一层
    QCOMPARE(core::composeEmailAddress("foo@163.com", "@163.com"), QString("foo@163.com"));
    QCOMPARE(core::composeEmailAddress("", "@163.com"), QString("@163.com"));

    // 归一化必须是幂等的：否则「打开设置页」本身就会改动用户配置
    const QStringList samples = {"foo", "foo@163.com", "foo@163.com@163.com", "foo@"};
    for (const QString &sample : samples) {
        const QString once = core::normalizeEmailAddress(sample);
        QCOMPARE(core::normalizeEmailAddress(once), once);
    }
}

void AnalysisTest::seatCatalogIsConsistent()
{
    for (const core::SeatTypeInfo &info : core::SeatTypeCatalog::all()) {
        const int field = int(info.field);
        if (info.name.isEmpty()) {
            QVERIFY(info.submitCode.isNull());  // EYBNUM 是无名占位列
            continue;
        }
        QCOMPARE(core::SeatTypeCatalog::byName(info.name), &info);
        QCOMPARE(core::SeatTypeCatalog::byField(field), &info);
        QVERIFY(!info.submitCode.isNull());
        QCOMPARE(core::SeatTypeCatalog::bySubmitCode(info.submitCode), &info);
        QCOMPARE(seatTypeNameToCode(info.name), info.submitCode);
        QCOMPARE(seatTypeNoToCode(TrainInfoEnum(field)), info.submitCode);
        QCOMPARE(seatTypeCodeToName(info.submitCode), info.name);
        QVERIFY(!info.priceCode.isNull());
        QCOMPARE(core::SeatTypeCatalog::byPriceCode(info.priceCode), &info);
        const auto bucket = core::SeatTypeCatalog::bucketOfPriceCode(info.priceCode);
        QVERIFY(bucket.has_value());
        QCOMPARE(*bucket, info.bucket);
        QCOMPARE(core::SeatTypeCatalog::ticketIndex(field), field - int(EGGNUM));
        QCOMPARE(core::SeatTypeCatalog::nameOfTicketIndex(field - int(EGGNUM)), info.name);
    }

    // 高级软卧的提交码必须是 '6'：历史实现写成了 'A'（高级动卧），
    // 与 ticketIndexToCode 的 '6' 冲突，用户会被下成别的席别。
    QCOMPARE(seatTypeNoToCode(EGRNUM), QChar('6'));
    QCOMPARE(core::SeatTypeCatalog::byTicketIndex(seatColumn(EGRNUM))->submitCode, QChar('6'));
    QCOMPARE(core::SeatTypeCatalog::ticketColumnCount(), int(EYPEX) - int(EGGNUM));

    // 占列的席别必须按 displayRank 有序，且档位不重复
    // （特等座/商务座同档是唯一的重复）。
    const auto &columns = core::SeatTypeCatalog::displayBuckets();
    QCOMPARE(columns.size(), 12);
    QCOMPARE(columns.first().first, core::PriceBucket::SpecialSeat);
    QCOMPARE(columns.first().second, ETZNUM);
    QCOMPARE(columns.at(1).second, ESWZNUM);
    QCOMPARE(columns.last().first, core::PriceBucket::Other);
    QCOMPARE(columns.last().second, EQTNUM);
}

// 旧实现的 trainSelectSeatType 会就地扣减 trainTicketInfo，同一份解析结果第二次调用
// 会选到不同席别；而且必须先手工调 initTrainTicketInfo，忘调就拿空结果。
// 现在矩阵只读、初始化在入口隐式完成。
void AnalysisTest::seatSelectionIsIdempotentAndInitIsImplicit()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("1"));
    setSeat(train, EZYNUM, QStringLiteral("5"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    configureSeatPrio(ctx, true, false, false, false, false);

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    // 故意不调 initTrainTicketInfo()：入口必须自己保证矩阵就绪。
    QStringList messages;
    const QVector<std::pair<int, int>> first =
        ana.trainSelectSeatType(0, true, ctx.seatTypes, 3, messages);
    QCOMPARE(int(first.size()), 1);
    QCOMPARE(first[0].first, seatColumn(EZYNUM));
    QCOMPARE(first[0].second, 3);

    // 第二次结果必须与第一次完全一致（不再"消耗"余票）。
    QStringList again;
    const QVector<std::pair<int, int>> second =
        ana.trainSelectSeatType(0, true, ctx.seatTypes, 3, again);
    QCOMPARE(int(second.size()), int(first.size()));
    for (int i = 0; i < int(first.size()); ++i) {
        QCOMPARE(second[i].first, first[i].first);
        QCOMPARE(second[i].second, first[i].second);
    }

    // 显式初始化与隐式初始化必须得到同一答案。
    Analysis explicitInit(trains, ctx);
    explicitInit.initTrainTicketInfo();
    QStringList explicitMessages;
    const QVector<std::pair<int, int>> explicitSeats =
        explicitInit.trainSelectSeatType(0, true, ctx.seatTypes, 3, explicitMessages);
    QCOMPARE(int(explicitSeats.size()), int(first.size()));
    for (int i = 0; i < int(first.size()); ++i) {
        QCOMPARE(explicitSeats[i].first, first[i].first);
        QCOMPARE(explicitSeats[i].second, first[i].second);
    }

    // 越界索引不再踩矩阵（旧实现会直接 operator[] 越界）。
    QStringList outOfRange;
    QVERIFY(ana.trainSelectSeatType(99, true, ctx.seatTypes, 1, outOfRange).isEmpty());
    QVERIFY(ana.trainSelectSeatType(-1, true, ctx.seatTypes, 1, outOfRange).isEmpty());
}

// analysis.cpp:22-38 —— 起始分钟/结束分钟都是闭区间，跨小时时中间整点直接放行。
void AnalysisTest::timeInRangeHonoursBothBoundaries()
{
    const TrainPrioSetting prio = timeRangePrio(8, 30, 12, 15);
    QVERIFY(!core::timeInRange(prio, 7, 59));
    QVERIFY(!core::timeInRange(prio, 8, 29));
    QVERIFY(core::timeInRange(prio, 8, 30));
    QVERIFY(core::timeInRange(prio, 9, 0));
    QVERIFY(core::timeInRange(prio, 11, 59));
    QVERIFY(core::timeInRange(prio, 12, 0));
    QVERIFY(core::timeInRange(prio, 12, 15));
    QVERIFY(!core::timeInRange(prio, 12, 16));
    QVERIFY(!core::timeInRange(prio, 13, 0));
}

// analysis.cpp:28-30 —— 起止在同一小时时只看分钟。
void AnalysisTest::timeInRangeSameHourUsesMinuteBounds()
{
    const TrainPrioSetting prio = timeRangePrio(10, 0, 10, 30);
    QVERIFY(!core::timeInRange(prio, 9, 59));
    QVERIFY(core::timeInRange(prio, 10, 0));
    QVERIFY(core::timeInRange(prio, 10, 30));
    QVERIFY(!core::timeInRange(prio, 10, 31));
    QVERIFY(!core::timeInRange(prio, 11, 0));

    // 起始分钟晚于结束分钟的退化区间永远不成立。
    const TrainPrioSetting reversed = timeRangePrio(10, 45, 10, 15);
    QVERIFY(!core::timeInRange(reversed, 10, 30));
    QVERIFY(!core::timeInRange(reversed, 10, 50));
}

// analysis.cpp:25-27 —— 首尾判断是线性的（hour < beginHour || hour > endHour），
// 所以 22:00-01:00 这种跨零点区间完全不可用：hour=1 在第一步就因为 1 < 22 被拒绝，
// 00:30、23:00 同理。这里把现状钉住（界面也不允许 start > end）。
void AnalysisTest::timeInRangeDoesNotWrapAcrossMidnight()
{
    const TrainPrioSetting prio = timeRangePrio(22, 0, 1, 0);
    QVERIFY(!core::timeInRange(prio, 21, 59));
    QVERIFY(!core::timeInRange(prio, 23, 0));
    QVERIFY(!core::timeInRange(prio, 0, 30));
    QVERIFY(!core::timeInRange(prio, 1, 0));
    QVERIFY(!core::timeInRange(prio, 1, 1));
}

// analysis.cpp:584-607 —— 按用户勾选顺序取席别，够人数就停。
void AnalysisTest::strictSeatTypePrioFollowsSelectionOrder()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("1"));
    setSeat(train, EZYNUM, QStringLiteral("5"));
    setSeat(train, ESWZNUM, QStringLiteral("9"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    configureSeatPrio(ctx, false, true, false, false, false);

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, false, ctx.seatTypes, 3, messages);

    QCOMPARE(int(seatVec.size()), 2);
    QCOMPARE(seatVec[0].first, seatColumn(EZENUM));
    QCOMPARE(seatVec[0].second, 1);
    QCOMPARE(seatVec[1].first, seatColumn(EZYNUM));
    QCOMPARE(seatVec[1].second, 2);
    QVERIFY(joined(messages).contains(QStringLiteral("按选中席别的顺序提交")));
    QVERIFY(joined(messages).contains(QStringLiteral("余票5张")));
    QVERIFY(!joined(messages).contains(QStringLiteral("余票不足")));

    // silent 只影响日志，不影响选择结果。
    Analysis quiet(trains, ctx);
    quiet.initTrainTicketInfo();
    QStringList quietMessages;
    const QVector<std::pair<int, int>> quietSeatVec =
        quiet.trainSelectSeatType(0, true, ctx.seatTypes, 3, quietMessages);
    QVERIFY(quietMessages.isEmpty());
    QCOMPARE(int(quietSeatVec.size()), 2);
    QCOMPARE(quietSeatVec[1].second, 2);
}

// analysis.cpp:603-607 —— 所有席别加起来也不够时保留已选部分并给出提示（余票不足提交）。
void AnalysisTest::strictSeatTypePrioReportsInsufficientTickets()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("1"));
    setSeat(train, EZYNUM, QStringLiteral("1"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    configureSeatPrio(ctx, false, true, false, false, false);

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, false, ctx.seatTypes, 5, messages);

    QCOMPARE(int(seatVec.size()), 2);
    QCOMPARE(seatVec[0].second + seatVec[1].second, 2);
    QVERIFY(joined(messages).contains(QStringLiteral("余票不足")));
}

// analysis.cpp:487-537 —— 先取余票最多的席别，剩余人数再按勾选顺序补第二个席别。
void AnalysisTest::sufficientSeatTypePrioPicksLargestThenFills()
{
    {
        QStringList train = makeTrain(QStringLiteral("G1"));
        setSeat(train, EZENUM, QStringLiteral("2"));
        setSeat(train, EZYNUM, QStringLiteral("4"));
        setSeat(train, ESWZNUM, QStringLiteral("9"));

        core::SelectionContext ctx;
        ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座"),
                                    QStringLiteral("商务座")};
        configureSeatPrio(ctx, true, false, false, false, false);
        QStringList logs;
        ctx.log = [&logs](const QString &message) { logs.append(message); };

        const QVector<QStringList> trains = {train};
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();

        QStringList messages;
        const QVector<std::pair<int, int>> seatVec =
            ana.trainSelectSeatType(0, false, ctx.seatTypes, 5, messages);

        QCOMPARE(int(seatVec.size()), 1);
        QCOMPARE(seatVec[0].first, seatColumn(ESWZNUM));
        QCOMPARE(seatVec[0].second, 5);
        QVERIFY(messages.isEmpty());
        QVERIFY(joined(logs).contains(QStringLiteral("余票充足的席别优先提交")));
        QVERIFY(joined(logs).contains(QStringLiteral("已选择席别商务座")));
    }
    {
        QStringList train = makeTrain(QStringLiteral("G2"));
        setSeat(train, EZENUM, QStringLiteral("2"));
        setSeat(train, EZYNUM, QStringLiteral("4"));

        core::SelectionContext ctx;
        ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
        configureSeatPrio(ctx, true, false, false, false, false);

        const QVector<QStringList> trains = {train};
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();

        QStringList messages;
        const QVector<std::pair<int, int>> seatVec =
            ana.trainSelectSeatType(0, true, ctx.seatTypes, 5, messages);

        // 一等座 4 张全拿，再补 1 张二等座。
        QCOMPARE(int(seatVec.size()), 2);
        QCOMPARE(seatVec[0].first, seatColumn(EZYNUM));
        QCOMPARE(seatVec[0].second, 4);
        QCOMPARE(seatVec[1].first, seatColumn(EZENUM));
        QCOMPARE(seatVec[1].second, 1);
    }
}

// analysis.cpp:637-647 —— 价格从低到高（无座、硬座、二等座、一等座……）。
void AnalysisTest::priceLowSeatTypePrioOrdersByPrice()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("1"));
    setSeat(train, EZYNUM, QStringLiteral("5"));
    setSeat(train, ESWZNUM, QStringLiteral("9"));

    core::SelectionContext ctx;
    // 勾选顺序故意与价格顺序相反，用来证明选中的不是“第一个勾选的”。
    ctx.seatTypes = QStringList{QStringLiteral("商务座"), QStringLiteral("一等座"),
                                QStringLiteral("二等座")};
    configureSeatPrio(ctx, false, false, true, false, false);

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, false, ctx.seatTypes, 3, messages);

    QCOMPARE(int(seatVec.size()), 2);
    QCOMPARE(seatVec[0].first, seatColumn(EZENUM));
    QCOMPARE(seatVec[0].second, 1);
    QCOMPARE(seatVec[1].first, seatColumn(EZYNUM));
    QCOMPARE(seatVec[1].second, 2);
    QVERIFY(joined(messages).contains(QStringLiteral("价格低的席别优先提交")));
}

// analysis.cpp:648-658 —— 价格从高到低（动卧、高级软卧、软卧、商务座……）。
void AnalysisTest::priceHighSeatTypePrioOrdersByPrice()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("1"));
    setSeat(train, EZYNUM, QStringLiteral("5"));
    setSeat(train, ESWZNUM, QStringLiteral("9"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座"),
                                QStringLiteral("商务座")};
    configureSeatPrio(ctx, false, false, false, true, false);

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, false, ctx.seatTypes, 3, messages);

    QCOMPARE(int(seatVec.size()), 1);
    QCOMPARE(seatVec[0].first, seatColumn(ESWZNUM));
    QCOMPARE(seatVec[0].second, 3);
    QVERIFY(joined(messages).contains(QStringLiteral("价格高的席别优先提交")));
}

// analysis.cpp:608-636 —— “余票充足”= 显示为“有”(100)，此时按人数一次提交。
void AnalysisTest::priceLowWhenSufficientSubmitsWholePassengerCount()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("有"));
    setSeat(train, EZYNUM, QStringLiteral("5"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("一等座"), QStringLiteral("二等座")};
    configureSeatPrio(ctx, false, false, false, false, true);

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, false, ctx.seatTypes, 5, messages);

    QCOMPARE(int(seatVec.size()), 1);
    QCOMPARE(seatVec[0].first, seatColumn(EZENUM));
    QCOMPARE(seatVec[0].second, 5);
    QVERIFY(joined(messages).contains(QStringLiteral("余票充足时价格低的席别优先提交")));
    QVERIFY(joined(messages).contains(QStringLiteral("余票充足")));
}

// analysis.cpp:633-636 —— 没有“有”的席别时退回“余票最多的席别优先”。
void AnalysisTest::priceLowWhenSufficientFallsBackToSufficient()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("2"));
    setSeat(train, EZYNUM, QStringLiteral("4"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    configureSeatPrio(ctx, false, false, false, false, true);
    QStringList logs;
    ctx.log = [&logs](const QString &message) { logs.append(message); };

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, false, ctx.seatTypes, 3, messages);

    QCOMPARE(int(seatVec.size()), 1);
    QCOMPARE(seatVec[0].first, seatColumn(EZYNUM));
    QCOMPARE(seatVec[0].second, 3);
    QVERIFY(joined(messages).contains(QStringLiteral("余票充足时价格低的席别优先提交")));
    QVERIFY(joined(logs).contains(QStringLiteral("余票充足的席别优先提交")));
}

// analysis.cpp:581-658 —— 规则判定顺序：余票充足 > 按勾选顺序 > 价格。
// 两个开关同时打开时，靠前的规则说了算。
void AnalysisTest::seatPriorityChainPrefersEarlierRule()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("1"));
    setSeat(train, EZYNUM, QStringLiteral("5"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    configureSeatPrio(ctx, true, true, false, false, false);

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, true, ctx.seatTypes, 3, messages);

    // 余票充足优先会选余票多的一等座；若按勾选顺序则会先拿二等座。
    QCOMPARE(int(seatVec.size()), 1);
    QCOMPARE(seatVec[0].first, seatColumn(EZYNUM));
    QCOMPARE(seatVec[0].second, 3);

    // 只开“按勾选顺序 + 价格低”：勾选顺序优先，选二等座。
    core::SelectionContext strictCtx;
    strictCtx.seatTypes = ctx.seatTypes;
    configureSeatPrio(strictCtx, false, true, true, false, false);
    Analysis strictAna(trains, strictCtx);
    strictAna.initTrainTicketInfo();
    QStringList strictMessages;
    const QVector<std::pair<int, int>> strictVec =
        strictAna.trainSelectSeatType(0, true, strictCtx.seatTypes, 3, strictMessages);
    QCOMPARE(int(strictVec.size()), 2);
    QCOMPARE(strictVec[0].first, seatColumn(EZENUM));
    QCOMPARE(strictVec[0].second, 1);
}

// analysis.cpp:211-286 —— 在“已选车次”里挑余票总数最多的那趟。
void AnalysisTest::sufficientTicketPrioSelectsTrainWithMostTickets()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("1"));
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("5"));
    QStringList d3 = makeTrain(QStringLiteral("D3"));
    setSeat(d3, EZENUM, QStringLiteral("3"));

    const QVector<QStringList> trains = {g1, g2, d3};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2"),
                                                QStringLiteral("D3")});
    configureTrainPrio(ctx, true, false, false, false);

    {
        core::SelectionContext threePassengers = ctx;
        threePassengers.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                                 QStringLiteral("c")};
        Analysis ana(trains, threePassengers);
        ana.initTrainTicketInfo();
        QCOMPARE(ana.sufficientTicketPrioSelectTrain(stationMap()), 1);
    }
    {
        // 10 人，partialSubmit=false：最多 5 张票也凑不齐，必须明确返回 -1。
        core::SelectionContext tenPassengers = ctx;
        QStringList names;
        for (int i = 0; i < 10; ++i) {
            names.append(QStringLiteral("p%1").arg(i));
        }
        tenPassengers.passengers = names;
        tenPassengers.grabSetting.ticketSetting.partialSubmit = false;
        Analysis strictAna(trains, tenPassengers);
        strictAna.initTrainTicketInfo();
        QCOMPARE(strictAna.sufficientTicketPrioSelectTrain(stationMap()), -1);
    }
    {
        // 同样的 10 人，partialSubmit=true 时退回“票最多的车次”。
        core::SelectionContext tenPassengersPartial = ctx;
        QStringList names;
        for (int i = 0; i < 10; ++i) {
            names.append(QStringLiteral("p%1").arg(i));
        }
        tenPassengersPartial.passengers = names;
        tenPassengersPartial.grabSetting.ticketSetting.partialSubmit = true;
        Analysis partialAna(trains, tenPassengersPartial);
        partialAna.initTrainTicketInfo();
        QCOMPARE(partialAna.sufficientTicketPrioSelectTrain(stationMap()), 1);
    }
    {
        // 未勾选的车次再多的票也不参与。
        core::SelectionContext onlyD3 = ctx;
        onlyD3.passengers = QStringList{QStringLiteral("a")};
        onlyD3.selectedTrainSet = labelSet(QStringList{QStringLiteral("D3")});
        Analysis d3Ana(trains, onlyD3);
        d3Ana.initTrainTicketInfo();
        QCOMPARE(d3Ana.sufficientTicketPrioSelectTrain(stationMap()), 2);
    }
}

// analysis.cpp:243-280 —— preferG 先只放行 G 字头，没有 G 时整轮重来（goto again）。
void AnalysisTest::sufficientTicketPrioPrefersGAndFallsBack()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("5"));
    QStringList d2 = makeTrain(QStringLiteral("D2"));
    setSeat(d2, EZENUM, QStringLiteral("9"));

    const QVector<QStringList> trains = {g1, d2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("D2")});
    configureTrainPrio(ctx, true, false, false, false);

    Analysis plain(trains, ctx);
    plain.initTrainTicketInfo();
    QCOMPARE(plain.sufficientTicketPrioSelectTrain(stationMap()), 1);

    core::SelectionContext preferG = ctx;
    preferG.grabSetting.trainPrio.preferGPrio = true;
    Analysis gAna(trains, preferG);
    gAna.initTrainTicketInfo();
    QCOMPARE(gAna.sufficientTicketPrioSelectTrain(stationMap()), 0);

    // 没有 G 字头时第二轮不再过滤，选票最多的那趟。
    QStringList d3 = makeTrain(QStringLiteral("D3"));
    setSeat(d3, EZENUM, QStringLiteral("9"));
    QStringList c4 = makeTrain(QStringLiteral("C4"));
    setSeat(c4, EZENUM, QStringLiteral("2"));
    const QVector<QStringList> noGTrains = {d3, c4};
    core::SelectionContext noG = preferG;
    noG.selectedTrainSet = labelSet(QStringList{QStringLiteral("D3"), QStringLiteral("C4")});
    Analysis noGAna(noGTrains, noG);
    noGAna.initTrainTicketInfo();
    QCOMPARE(noGAna.sufficientTicketPrioSelectTrain(stationMap()), 0);

    // 有 G 但票不够时不会“退而求其次”去别的车型：partialSubmit=false 返回 -1。
    QStringList g5 = makeTrain(QStringLiteral("G5"));
    setSeat(g5, EZENUM, QStringLiteral("1"));
    QStringList d6 = makeTrain(QStringLiteral("D6"));
    setSeat(d6, EZENUM, QStringLiteral("9"));
    const QVector<QStringList> mixed = {g5, d6};
    core::SelectionContext shortG = preferG;
    shortG.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                    QStringLiteral("c")};
    shortG.selectedTrainSet = labelSet(QStringList{QStringLiteral("G5"), QStringLiteral("D6")});
    shortG.grabSetting.ticketSetting.partialSubmit = false;
    Analysis shortAna(mixed, shortG);
    shortAna.initTrainTicketInfo();
    QCOMPARE(shortAna.sufficientTicketPrioSelectTrain(stationMap()), -1);
}

// analysis.cpp:250-255 —— preferD 只放行 D 字头。
void AnalysisTest::sufficientTicketPrioPrefersD()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("9"));
    QStringList d2 = makeTrain(QStringLiteral("D2"));
    setSeat(d2, EZENUM, QStringLiteral("5"));

    const QVector<QStringList> trains = {g1, d2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("D2")});
    configureTrainPrio(ctx, true, false, false, false);

    Analysis plain(trains, ctx);
    plain.initTrainTicketInfo();
    QCOMPARE(plain.sufficientTicketPrioSelectTrain(stationMap()), 0);

    ctx.grabSetting.trainPrio.preferDPrio = true;
    Analysis preferD(trains, ctx);
    preferD.initTrainTicketInfo();
    QCOMPARE(preferD.sufficientTicketPrioSelectTrain(stationMap()), 1);
}

// analysis.cpp:735-748 —— 车次规则也是链式优先级，余票充足规则排最前。
void AnalysisTest::sufficientTicketPrioOutranksStrictTrainPrio()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("9"));
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("5"));

    const QVector<QStringList> trains = {g1, g2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                 QStringLiteral("c")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
    ctx.grabSetting.ticketSetting.partialSubmit = false;
    configureTrainPrio(ctx, true, true, false, false);

    std::pair<QString, QString> ticketStr;
    QVector<QPair<QString, QChar>> submitSeatType;
    Analysis both(trains, ctx);
    QCOMPARE(both.analysisTrain(ticketStr, submitSeatType, stationMap()), 0);

    // 关掉余票充足规则后按勾选顺序：G2 虽然票少但排第一且够 3 人。
    ctx.grabSetting.trainPrio.sufficientTicketPrio = false;
    Analysis strictOnly(trains, ctx);
    QCOMPARE(strictOnly.analysisTrain(ticketStr, submitSeatType, stationMap()), 1);
}

// analysis.cpp:288-340 —— 按 selectedTrainList 顺序，第一趟票够的就走；
// partialSubmit 打开时票不够也挑票最多的一趟。
void AnalysisTest::strictTrainPrioFollowsSelectionOrderAndPartialSubmit()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("1"));
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("5"));
    QStringList g3 = makeTrain(QStringLiteral("G3"));
    setSeat(g3, EZENUM, QStringLiteral("9"));

    const QVector<QStringList> trains = {g1, g2, g3};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                 QStringLiteral("c")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G3"), QStringLiteral("G2"),
                                                QStringLiteral("G1")});
    configureTrainPrio(ctx, false, true, false, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    {
        ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();
        QCOMPARE(ana.strictTrainPrioSelectTrain(stationMap()), 1);
    }
    {
        // G1 排第一但只有 1 张票，继续看 G2。
        ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();
        QCOMPARE(ana.strictTrainPrioSelectTrain(stationMap()), 1);
    }
    {
        // 10 人时谁都凑不齐：partialSubmit=false 返回 -1。
        ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                     QStringLiteral("c"), QStringLiteral("d"),
                                     QStringLiteral("e"), QStringLiteral("f"),
                                     QStringLiteral("g"), QStringLiteral("h"),
                                     QStringLiteral("i"), QStringLiteral("j")};
        ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();
        QCOMPARE(ana.strictTrainPrioSelectTrain(stationMap()), -1);

        // 同样的输入打开 partialSubmit：挑票最多的 G2。
        ctx.grabSetting.ticketSetting.partialSubmit = true;
        Analysis partialAna(trains, ctx);
        partialAna.initTrainTicketInfo();
        QCOMPARE(partialAna.strictTrainPrioSelectTrain(stationMap()), 1);
    }
}

// analysis.cpp:313-316 —— 冻结车次直接跳过，回调收到的是 trainLabel。
void AnalysisTest::strictTrainPrioSkipsFrozenTrain()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("5"));
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("9"));

    const QVector<QStringList> trains = {g1, g2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                 QStringLiteral("c")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
    configureTrainPrio(ctx, false, true, false, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    QStringList frozenCalls;
    ctx.isTrainFrozen = [&frozenCalls](const QString &trainLabel) {
        frozenCalls.append(trainLabel);
        return trainLabel == labelFor(QStringLiteral("G2"));
    };

    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();
    QCOMPARE(ana.strictTrainPrioSelectTrain(stationMap()), 0);
    QVERIFY(frozenCalls.contains(labelFor(QStringLiteral("G2"))));
    QVERIFY(frozenCalls.contains(labelFor(QStringLiteral("G1"))));

    // 只选了被冻结的车：没有可提交项。
    core::SelectionContext frozenOnly = ctx;
    frozenOnly.selectedTrainSet = labelSet(QStringList{QStringLiteral("G2")});
    frozenOnly.selectedTrainList = labelList(QStringList{QStringLiteral("G2")});
    frozenOnly.passengers = QStringList{QStringLiteral("a")};
    Analysis frozenAna(trains, frozenOnly);
    frozenAna.initTrainTicketInfo();
    QCOMPARE(frozenAna.strictTrainPrioSelectTrain(stationMap()), -1);
}

// analysis.cpp:342-399 —— 票够的车次里选历时最短的；都不够时按 partialSubmit 回退。
void AnalysisTest::travelTimeShortPrioSelectsShortestEligible()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"), QStringLiteral("08:00"),
                               QStringLiteral("06:00"));
    setSeat(g1, EZENUM, QStringLiteral("5"));
    QStringList g2 = makeTrain(QStringLiteral("G2"), QStringLiteral("08:00"),
                               QStringLiteral("03:30"));
    setSeat(g2, EZENUM, QStringLiteral("5"));
    QStringList g3 = makeTrain(QStringLiteral("G3"), QStringLiteral("08:00"),
                               QStringLiteral("04:00"));
    setSeat(g3, EZENUM, QStringLiteral("1"));

    const QVector<QStringList> trains = {g1, g2, g3};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                 QStringLiteral("c")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2"),
                                                QStringLiteral("G3")});
    configureTrainPrio(ctx, false, false, true, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    {
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();
        QCOMPARE(ana.strictTravelTimePrioSelectTrain(stationMap()), 1);
    }
    {
        // 冻结最短的那趟，退到第二短的 G1。
        core::SelectionContext frozen = ctx;
        frozen.isTrainFrozen = [](const QString &trainLabel) {
            return trainLabel == labelFor(QStringLiteral("G2"));
        };
        Analysis ana(trains, frozen);
        ana.initTrainTicketInfo();
        QCOMPARE(ana.strictTravelTimePrioSelectTrain(stationMap()), 0);
    }
    {
        // 10 人时没人够票：partialSubmit 关 -> -1，开 -> 票最多的 G1。
        QStringList ten;
        for (int i = 0; i < 10; ++i) {
            ten.append(QStringLiteral("p%1").arg(i));
        }
        core::SelectionContext tenStrict = ctx;
        tenStrict.passengers = ten;
        Analysis strictAna(trains, tenStrict);
        strictAna.initTrainTicketInfo();
        QCOMPARE(strictAna.strictTravelTimePrioSelectTrain(stationMap()), -1);

        core::SelectionContext tenPartial = tenStrict;
        tenPartial.grabSetting.ticketSetting.partialSubmit = true;
        Analysis partialAna(trains, tenPartial);
        partialAna.initTrainTicketInfo();
        QCOMPARE(partialAna.strictTravelTimePrioSelectTrain(stationMap()), 0);
    }
}

// analysis.cpp:401-451 —— 指定车次号时按车次号过滤，否则按已选车次集合。
void AnalysisTest::strictStartTimePrioFiltersByCodeOrSelection()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"), QStringLiteral("08:00"));
    setSeat(g1, EZENUM, QStringLiteral("1"));
    QStringList g2 = makeTrain(QStringLiteral("G2"), QStringLiteral("09:00"));
    setSeat(g2, EZENUM, QStringLiteral("5"));
    QStringList g3 = makeTrain(QStringLiteral("G3"), QStringLiteral("10:00"));
    setSeat(g3, EZENUM, QStringLiteral("9"));

    const QVector<QStringList> trains = {g1, g2, g3};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                 QStringLiteral("c")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    configureTrainPrio(ctx, false, false, false, true);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();
    QCOMPARE(ana.strictStartTimePrioSelectTrain(stationMap(), QString(),
                                                ctx.seatTypes, ctx.selectedTrainSet, 3), 1);
    // 指定 G3：即使它没被勾选、票最多，也按车次号命中。
    QCOMPARE(ana.strictStartTimePrioSelectTrain(stationMap(), QStringLiteral("G3"),
                                                ctx.seatTypes, ctx.selectedTrainSet, 3), 2);
    QCOMPARE(ana.strictStartTimePrioSelectTrain(stationMap(), QStringLiteral("G9"),
                                                ctx.seatTypes, ctx.selectedTrainSet, 3), -1);

    // 10 人：partialSubmit 关 -> -1；开 -> 已选车里票最多的 G2。
    core::SelectionContext tenStrict = ctx;
    QStringList ten;
    for (int i = 0; i < 10; ++i) {
        ten.append(QStringLiteral("p%1").arg(i));
    }
    tenStrict.passengers = ten;
    Analysis strictAna(trains, tenStrict);
    strictAna.initTrainTicketInfo();
    QCOMPARE(strictAna.strictStartTimePrioSelectTrain(stationMap(), QString(),
                                                      ctx.seatTypes, ctx.selectedTrainSet, 10), -1);

    tenStrict.grabSetting.ticketSetting.partialSubmit = true;
    Analysis partialAna(trains, tenStrict);
    partialAna.initTrainTicketInfo();
    QCOMPARE(partialAna.strictStartTimePrioSelectTrain(stationMap(), QString(),
                                                       ctx.seatTypes, ctx.selectedTrainSet, 10), 1);

    // 冻结 G2 后，已选车里没有够票的。
    core::SelectionContext frozen = ctx;
    frozen.isTrainFrozen = [](const QString &trainLabel) {
        return trainLabel == labelFor(QStringLiteral("G2"));
    };
    Analysis frozenAna(trains, frozen);
    frozenAna.initTrainTicketInfo();
    QCOMPARE(frozenAna.strictStartTimePrioSelectTrain(stationMap(), QString(),
                                                      ctx.seatTypes, ctx.selectedTrainSet, 3), -1);
}

// analysis.cpp:256-264 —— 优先时间段过滤：边界包含、按 ESTARTTIME 的 HH:MM 解析。
void AnalysisTest::preferTimeRangePrioKeepsTrainsInsideWindow()
{
    QStringList k1 = makeTrain(QStringLiteral("K1"), QStringLiteral("08:29"));
    setSeat(k1, EZENUM, QStringLiteral("9"));
    QStringList g2 = makeTrain(QStringLiteral("G2"), QStringLiteral("08:30"));
    setSeat(g2, EZENUM, QStringLiteral("1"));
    QStringList g3 = makeTrain(QStringLiteral("G3"), QStringLiteral("12:15"));
    setSeat(g3, EZENUM, QStringLiteral("1"));
    QStringList g4 = makeTrain(QStringLiteral("G4"), QStringLiteral("12:16"));
    setSeat(g4, EZENUM, QStringLiteral("9"));

    const QVector<QStringList> trains = {k1, g2, g3, g4};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(
        QStringList{QStringLiteral("K1"), QStringLiteral("G2"), QStringLiteral("G3"),
                    QStringLiteral("G4")});
    configureTrainPrio(ctx, true, false, false, false);
    ctx.grabSetting.trainPrio.preferTimeRangePrio = true;
    configureRange(ctx, 8, 30, 12, 15);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();
    // 08:29 / 12:16 票更多但都在窗口外；窗口内先命中的是 08:30。
    QCOMPARE(ana.sufficientTicketPrioSelectTrain(stationMap()), 1);
}

// analysis.cpp:277-280 —— 窗口内没有车时整轮重来，不会直接判无票。
void AnalysisTest::preferTimeRangePrioFallsBackWhenWindowIsEmpty()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"), QStringLiteral("05:00"));
    setSeat(g1, EZENUM, QStringLiteral("9"));
    QStringList g2 = makeTrain(QStringLiteral("G2"), QStringLiteral("18:00"));
    setSeat(g2, EZENUM, QStringLiteral("5"));

    const QVector<QStringList> trains = {g1, g2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    configureTrainPrio(ctx, true, false, false, false);
    ctx.grabSetting.trainPrio.preferTimeRangePrio = true;
    configureRange(ctx, 12, 0, 13, 0);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();
    QCOMPARE(ana.sufficientTicketPrioSelectTrain(stationMap()), 0);
}

// analysis.cpp:780-797 —— 中转查询用的“就这一趟车”入口，同样受 partialSubmit 影响。
void AnalysisTest::analysisOneTrainHonoursPartialSubmit()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("无"));
    QStringList g5 = makeTrain(QStringLiteral("G5"));
    setSeat(g5, EZENUM, QStringLiteral("2"));

    const QVector<QStringList> trains = {g1, g5};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b")};
    configureTrainPrio(ctx, true, false, false, false);
    configureSeatPrio(ctx, false, false, false, false, true);

    {
        Analysis ana(trains, ctx);
        QVector<std::pair<int, int>> seatVec;
        QCOMPARE(ana.analysisOneTrain(seatVec, stationMap(), QStringLiteral("G5"),
                                      ctx.seatTypes, 2), 1);
        QCOMPARE(int(seatVec.size()), 1);
        QCOMPARE(seatVec[0].first, seatColumn(EZENUM));
        QCOMPARE(seatVec[0].second, 2);
    }
    {
        // partialSubmit=false 且人数超过余票：不选车，也就没有 seatVec。
        core::SelectionContext strict = ctx;
        strict.grabSetting.ticketSetting.partialSubmit = false;
        Analysis ana(trains, strict);
        QVector<std::pair<int, int>> seatVec;
        QCOMPARE(ana.analysisOneTrain(seatVec, stationMap(), QStringLiteral("G5"),
                                      strict.seatTypes, 3), -1);
        QVERIFY(seatVec.isEmpty());
    }
    {
        // 默认 partialSubmit=true：票不够也返回车次，交给上层决定。
        Analysis ana(trains, ctx);
        QVector<std::pair<int, int>> seatVec;
        QCOMPARE(ana.analysisOneTrain(seatVec, stationMap(), QStringLiteral("G5"),
                                      ctx.seatTypes, 3), 1);
    }
    {
        Analysis ana(trains, ctx);
        QVector<std::pair<int, int>> seatVec;
        QCOMPARE(ana.analysisOneTrain(seatVec, stationMap(), QStringLiteral("G9"),
                                      ctx.seatTypes, 1), -1);
        QCOMPARE(ana.analysisOneTrain(seatVec, stationMap(), QStringLiteral("G1"),
                                      ctx.seatTypes, 1), -1);
    }
}

// analysis.cpp:724-778 —— 车次选择 + 席别选择 + 提交串生成 的整条通路。
void AnalysisTest::analysisTrainEndToEndUsesStrictTrainPrio()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"), QStringLiteral("08:00"),
                               QStringLiteral("01:00"));
    setSeat(g1, EZENUM, QStringLiteral("1"));
    QStringList g2 = makeTrain(QStringLiteral("G2"), QStringLiteral("09:00"),
                               QStringLiteral("02:00"));
    setSeat(g2, EZENUM, QStringLiteral("3"));

    const QVector<QStringList> trains = {g1, g2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("张三"), QStringLiteral("李四")};
    ctx.allPassengers = QVector<core::Passenger>{
        makePassenger(QStringLiteral("张三"), QStringLiteral("1"),
                      QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
                      QStringLiteral("enc-zhang")),
        makePassenger(QStringLiteral("李四"), QStringLiteral("1"),
                      QStringLiteral("110101199202022345"), QStringLiteral("13900000000"),
                      QStringLiteral("enc-li"))};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
    configureTrainPrio(ctx, false, true, false, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;
    QStringList logs;
    ctx.log = [&logs](const QString &message) { logs.append(message); };

    Analysis ana(trains, ctx);
    std::pair<QString, QString> ticketStr;
    QVector<QPair<QString, QChar>> submitSeatType;
    QCOMPARE(ana.analysisTrain(ticketStr, submitSeatType, stationMap()), 1);

    QCOMPARE(int(submitSeatType.size()), 2);
    QCOMPARE(submitSeatType[0].first, QStringLiteral("张三"));
    QCOMPARE(submitSeatType[0].second, QChar('O'));
    QCOMPARE(submitSeatType[1].first, QStringLiteral("李四"));
    QCOMPARE(submitSeatType[1].second, QChar('O'));
    QVERIFY(!ticketStr.first.isEmpty());
    QVERIFY(!ticketStr.second.isEmpty());

    const QString logText = joined(logs);
    QVERIFY(logText.contains(QStringLiteral("按选中车次的顺序提交")));
    QVERIFY(logText.contains(QStringLiteral("已选中车次G2")));
    QVERIFY(logText.contains(QStringLiteral("正在生成提交信息")));
    // 票够时不会出现“余票不足提交”的提示。
    QVERIFY(!logText.contains(QStringLiteral("余票不足")));
}

// analysis.cpp:749-777 —— 没有可订车次时返回 -1，不写 ticketStr、不打“已选中”日志。
void AnalysisTest::analysisTrainReturnsMinusOneWhenNothingIsBookable()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("无"));
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("无"));

    const QVector<QStringList> trains = {g1, g2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    configureTrainPrio(ctx, false, true, false, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;
    QStringList logs;
    ctx.log = [&logs](const QString &message) { logs.append(message); };

    Analysis ana(trains, ctx);
    std::pair<QString, QString> ticketStr;
    QVector<QPair<QString, QChar>> submitSeatType;
    QCOMPARE(ana.analysisTrain(ticketStr, submitSeatType, stationMap()), -1);
    QVERIFY(ticketStr.first.isEmpty());
    QVERIFY(ticketStr.second.isEmpty());
    QVERIFY(submitSeatType.isEmpty());
    QVERIFY(logs.isEmpty());
}

// analysis.cpp:735-748 + trainFrozen —— 冻结车次不参与，也不产生“已选中”日志。
void AnalysisTest::analysisTrainSkipsFrozenTrains()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("5"));

    const QVector<QStringList> trains = {g1};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1")});
    configureTrainPrio(ctx, false, true, false, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    int frozenCalls = 0;
    ctx.isTrainFrozen = [&frozenCalls](const QString &trainLabel) {
        ++frozenCalls;
        return trainLabel == labelFor(QStringLiteral("G1"));
    };
    QStringList logs;
    ctx.log = [&logs](const QString &message) { logs.append(message); };

    Analysis ana(trains, ctx);
    std::pair<QString, QString> ticketStr;
    QVector<QPair<QString, QChar>> submitSeatType;
    QCOMPARE(ana.analysisTrain(ticketStr, submitSeatType, stationMap()), -1);
    QCOMPARE(frozenCalls, 1);
    QVERIFY(ticketStr.first.isEmpty());
    QVERIFY(logs.isEmpty());
}

// analysis.cpp:205-209 —— 换一批车次后必须重算余票表，不能沿用上一批的缓存。
void AnalysisTest::setAnalysisTrainReplacesTicketData()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("1"));
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("5"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                 QStringLiteral("c")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    configureTrainPrio(ctx, false, true, false, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;
    QStringList logs;
    ctx.log = [&logs](const QString &message) { logs.append(message); };

    const QVector<QStringList> firstTrains = {g1};
    Analysis ana(firstTrains, ctx);
    std::pair<QString, QString> ticketStr;
    QVector<QPair<QString, QChar>> submitSeatType;
    QCOMPARE(ana.analysisTrain(ticketStr, submitSeatType, stationMap()), -1);

    const QVector<QStringList> secondTrains = {g2};
    ana.setAnalysisTrain(secondTrains);
    QCOMPARE(ana.analysisTrain(ticketStr, submitSeatType, stationMap()), 0);
    QVERIFY(joined(logs).contains(QStringLiteral("已选中车次G2")));
}

// analysis.cpp:663-722 + 700-701 —— 学生票开关决定提交串里的票种：
// isStudent=true 原样保留 "3"（学生票），否则 "3" 被降级成 "1"（成人票）。
void AnalysisTest::generateSubmitTicketKeepsStudentPassengerType()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("2"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("张三"), QStringLiteral("李四")};
    ctx.allPassengers = QVector<core::Passenger>{
        makePassenger(QStringLiteral("张三"), QStringLiteral("3"),
                      QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
                      QStringLiteral("enc-zhang")),
        makePassenger(QStringLiteral("李四"), QStringLiteral("1"),
                      QStringLiteral("110101199202022345"), QStringLiteral("13900000000"),
                      QStringLiteral("enc-li"))};
    configureSeatPrio(ctx, false, true, false, false, false);
    ctx.grabSetting.isStudent = true;

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();
    QStringList messages;
    QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, true, ctx.seatTypes, 2, messages);
    QCOMPARE(int(seatVec.size()), 1);

    QVector<QPair<QString, QChar>> submitSeatType;
    const std::pair<QString, QString> ticketStr =
        ana.generateSubmitTicketInfo(0, seatVec, submitSeatType);

    QCOMPARE(int(submitSeatType.size()), 2);
    QCOMPARE(submitSeatType[0].first, QStringLiteral("张三"));
    QCOMPARE(submitSeatType[0].second, QChar('O'));

    // 每名旅客 9 个字段（以 %2C 代替逗号分隔），第 3 个字段是票种。
    const QStringList submit = submitFields(ticketStr.first);
    QCOMPARE(int(submit.size()), 18);
    QCOMPARE(submit[0], QStringLiteral("O"));
    QCOMPARE(submit[1], QStringLiteral("0"));
    QCOMPARE(submit[2], QStringLiteral("3"));
    QCOMPARE(submit[3], QString::fromLatin1(QStringLiteral("张三").toUtf8().toPercentEncoding()));
    QCOMPARE(submit[4], QStringLiteral("1"));
    QCOMPARE(submit[5], QStringLiteral("110101199001011234"));
    QCOMPARE(submit[6], QStringLiteral("13800000000"));
    QCOMPARE(submit[7], QStringLiteral("N"));
    QCOMPARE(submit[8], QStringLiteral("enc-zhang"));
    QCOMPARE(submit[11], QStringLiteral("1"));

    // 老版本乘客串每名旅客 4 个字段：姓名、证件类型、证件号、票种。
    const QStringList oldPassenger = submitFields(ticketStr.second);
    QCOMPARE(int(oldPassenger.size()), 8);
    QCOMPARE(oldPassenger[3], QStringLiteral("3"));
    QCOMPARE(oldPassenger[7], QStringLiteral("1"));
}

// analysis.cpp:700-701 —— 非学生模式下 "3" 必须写成 "1"，否则 12306 拒单。
void AnalysisTest::generateSubmitTicketConvertsChildPassengerType()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("2"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("张三"), QStringLiteral("李四")};
    ctx.allPassengers = QVector<core::Passenger>{
        makePassenger(QStringLiteral("张三"), QStringLiteral("3"),
                      QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
                      QStringLiteral("enc-zhang")),
        makePassenger(QStringLiteral("李四"), QStringLiteral("1"),
                      QStringLiteral("110101199202022345"), QStringLiteral("13900000000"),
                      QStringLiteral("enc-li"))};
    configureSeatPrio(ctx, false, true, false, false, false);
    ctx.grabSetting.isStudent = false;

    const QVector<QStringList> trains = {train};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();
    QStringList messages;
    const QVector<std::pair<int, int>> seatVec =
        ana.trainSelectSeatType(0, true, ctx.seatTypes, 2, messages);

    QVector<std::pair<int, int>> mutableSeats = seatVec;
    QVector<QPair<QString, QChar>> submitSeatType;
    const std::pair<QString, QString> ticketStr =
        ana.generateSubmitTicketInfo(0, mutableSeats, submitSeatType);

    const QStringList submit = submitFields(ticketStr.first);
    QCOMPARE(int(submit.size()), 18);
    QCOMPARE(submit[2], QStringLiteral("1"));
    QCOMPARE(submit[11], QStringLiteral("1"));

    const QStringList oldPassenger = submitFields(ticketStr.second);
    QCOMPARE(int(oldPassenger.size()), 8);
    QCOMPARE(oldPassenger[3], QStringLiteral("1"));
    QCOMPARE(oldPassenger[7], QStringLiteral("1"));
}

// analysis.cpp:684-687 —— 无座的提交码要换成二等座（O）或硬座（1），
// 取决于这趟车到底有没有二等座车厢（余票表里该列不是 -1）。
void AnalysisTest::noSeatSubmitCodeFallsBackToSecondClassOrHardSeat()
{
    {
        QStringList train = makeTrain(QStringLiteral("G1"));
        setSeat(train, EWZNUM, QStringLiteral("5"));
        setSeat(train, EZENUM, QStringLiteral("有"));

        core::SelectionContext ctx;
        ctx.seatTypes = QStringList{QStringLiteral("无座")};
        ctx.passengers = QStringList{QStringLiteral("张三")};
        ctx.allPassengers = QVector<core::Passenger>{
            makePassenger(QStringLiteral("张三"), QStringLiteral("1"),
                          QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
                          QStringLiteral("enc-zhang"))};
        configureSeatPrio(ctx, false, true, false, false, false);

        const QVector<QStringList> trains = {train};
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();
        QStringList messages;
        QVector<std::pair<int, int>> seatVec =
            ana.trainSelectSeatType(0, true, ctx.seatTypes, 1, messages);
        QCOMPARE(int(seatVec.size()), 1);
        QCOMPARE(seatVec[0].first, seatColumn(EWZNUM));

        QVector<QPair<QString, QChar>> submitSeatType;
        ana.generateSubmitTicketInfo(0, seatVec, submitSeatType);
        QCOMPARE(int(submitSeatType.size()), 1);
        QCOMPARE(submitSeatType[0].second, QChar('O'));
    }
    {
        QStringList train = makeTrain(QStringLiteral("K1"));
        setSeat(train, EWZNUM, QStringLiteral("5"));
        // 二等座列保持 "*"（-1）：这趟车没有二等座，无座只能按硬座提交。
        core::SelectionContext ctx;
        ctx.seatTypes = QStringList{QStringLiteral("无座")};
        ctx.passengers = QStringList{QStringLiteral("张三")};
        ctx.allPassengers = QVector<core::Passenger>{
            makePassenger(QStringLiteral("张三"), QStringLiteral("1"),
                          QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
                          QStringLiteral("enc-zhang"))};
        configureSeatPrio(ctx, false, true, false, false, false);

        const QVector<QStringList> trains = {train};
        Analysis ana(trains, ctx);
        ana.initTrainTicketInfo();
        QStringList messages;
        QVector<std::pair<int, int>> seatVec =
            ana.trainSelectSeatType(0, true, ctx.seatTypes, 1, messages);
        QCOMPARE(int(seatVec.size()), 1);

        QVector<QPair<QString, QChar>> submitSeatType;
        ana.generateSubmitTicketInfo(0, seatVec, submitSeatType);
        QCOMPARE(int(submitSeatType.size()), 1);
        QCOMPARE(submitSeatType[0].second, QChar('1'));
    }
}

// analysis.cpp:453-485 + 833-834 —— “无”(0) 与 “*”(-1) 在候补判定里含义不同：
// 卖光可以候补，这趟车没有该席别则不能。
void AnalysisTest::ticketTextMappingDistinguishesSoldOutFromUnavailable()
{
    QStringList soldOut = makeTrain(QStringLiteral("G1"));
    markCandidateTrain(soldOut);
    setSeat(soldOut, EZENUM, QStringLiteral("无"));
    QStringList unavailable = makeTrain(QStringLiteral("G2"));
    markCandidateTrain(unavailable);
    setSeat(unavailable, EZENUM, QStringLiteral("*"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    QVector<QChar> recorded;
    ctx.addCandidateSeatType = [&recorded](QChar code) { recorded.append(code); };

    const QVector<QStringList> trains = {soldOut, unavailable};
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    const QString date = QStringLiteral("2026-12-01");
    CandidateDateInfo info;
    QStringList messages;
    QVERIFY(ana.mayCandidate(stationMap(), date, ctx.seatTypes, ctx.selectedTrainSet,
                             messages, &info));

    // 只有“无”产生了席别码，因此只有 G1 进入候选结构；G2 的“*”被跳过。
    QCOMPARE(int(info.train.size()), 1);
    QCOMPARE(info.date, date);
    QVERIFY(info.hasUpdate);
    QCOMPARE(info.train[0].trainCode, QStringLiteral("G1"));
    QCOMPARE(int(info.train[0].seatType.size()), 1);
    QCOMPARE(info.train[0].seatType[0], QChar('O'));
    QCOMPARE(int(recorded.size()), 1);
    QCOMPARE(recorded[0], QChar('O'));
    QVERIFY(messages.isEmpty());
}

// analysis.cpp:799-862 —— 候补席别收集：跳过“其他”“无座”，其余 0 张票即候选。
void AnalysisTest::mayCandidateCollectsSeatCodes()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    markCandidateTrain(g1);
    setSeat(g1, EZENUM, QStringLiteral("0"));
    setSeat(g1, EZYNUM, QStringLiteral("5"));
    setSeat(g1, EWZNUM, QStringLiteral("0"));
    setSeat(g1, EQTNUM, QStringLiteral("0"));
    // 商务座保持 "*"(-1)：不存在的席别不进候选。

    const QVector<QStringList> trains = {g1};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座"),
                                QStringLiteral("无座"), QStringLiteral("其他"),
                                QStringLiteral("商务座")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    QVector<QChar> recorded;
    ctx.addCandidateSeatType = [&recorded](QChar code) { recorded.append(code); };

    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    CandidateDateInfo info;
    QStringList messages;
    QVERIFY(ana.mayCandidate(stationMap(), QStringLiteral("2026-12-01"), ctx.seatTypes,
                             ctx.selectedTrainSet, messages, &info));
    QCOMPARE(int(info.train.size()), 1);
    QCOMPARE(info.train[0].trainCode, QStringLiteral("G1"));
    QCOMPARE(info.train[0].secretStr, QStringLiteral("secret-G1"));
    QCOMPARE(int(info.train[0].seatType.size()), 1);
    QCOMPARE(info.train[0].seatType[0], QChar('O'));
    QCOMPARE(int(recorded.size()), 1);
    QCOMPARE(recorded[0], QChar('O'));
    QVERIFY(messages.isEmpty());

    // forceCandidate：只要该席别存在（!= -1）就纳入候选，哪怕还有票。
    core::SelectionContext forced = ctx;
    forced.candidateSetting.forceCandidate = true;
    QVector<QChar> forcedCodes;
    forced.addCandidateSeatType = [&forcedCodes](QChar code) { forcedCodes.append(code); };
    Analysis forcedAna(trains, forced);
    forcedAna.initTrainTicketInfo();
    CandidateDateInfo forcedInfo;
    QStringList forcedMessages;
    QVERIFY(forcedAna.mayCandidate(stationMap(), QStringLiteral("2026-12-01"), forced.seatTypes,
                                   forced.selectedTrainSet, forcedMessages, &forcedInfo));
    QCOMPARE(int(forcedInfo.train.size()), 1);
    QCOMPARE(int(forcedInfo.train[0].seatType.size()), 2);
    QCOMPARE(forcedInfo.train[0].seatType[0], QChar('O'));
    QCOMPARE(forcedInfo.train[0].seatType[1], QChar('M'));
    QCOMPARE(int(forcedCodes.size()), 2);
}

// analysis.cpp:838-843 —— ECANDIDATESEATLIMIT 命中的席别被跳过并提示。
void AnalysisTest::mayCandidateHonoursForceCandidateAndSeatLimit()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    markCandidateTrain(g1);
    setSeat(g1, EZENUM, QStringLiteral("0"));
    setSeat(g1, EZYNUM, QStringLiteral("5"));
    g1[ECANDIDATESEATLIMIT] = QStringLiteral("OM");

    const QVector<QStringList> trains = {g1};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    ctx.candidateSetting.forceCandidate = true;
    QVector<QChar> recorded;
    ctx.addCandidateSeatType = [&recorded](QChar code) { recorded.append(code); };

    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    CandidateDateInfo info;
    QStringList messages;
    // 两个席别都被限流跳过：没有可提交项，返回 false，候选结构为空。
    QVERIFY(!ana.mayCandidate(stationMap(), QStringLiteral("2026-12-01"), ctx.seatTypes,
                              ctx.selectedTrainSet, messages, &info));
    QCOMPARE(int(messages.size()), 2);
    QVERIFY(joined(messages).contains(QStringLiteral("提交的候补订单较多")));
    QVERIFY(joined(messages).contains(QStringLiteral("当前G1车次二等座")));
    QVERIFY(info.train.isEmpty());
    QVERIFY(recorded.isEmpty());
}

// analysis.cpp:814-826 —— 没 secret、非候选车、未被勾选的车次都不进入候选结构。
void AnalysisTest::mayCandidateSkipsTrainsThatAreNotEligible()
{
    QStringList eligible = makeTrain(QStringLiteral("G1"));
    markCandidateTrain(eligible);
    setSeat(eligible, EZENUM, QStringLiteral("0"));

    QStringList notCandidate = makeTrain(QStringLiteral("G2"));
    notCandidate[ECANDIDATETRAINFLAG] = QStringLiteral("0");
    setSeat(notCandidate, EZENUM, QStringLiteral("0"));

    QStringList notSelected = makeTrain(QStringLiteral("G3"));
    markCandidateTrain(notSelected);
    setSeat(notSelected, EZENUM, QStringLiteral("0"));

    QStringList noSecret = makeTrain(QStringLiteral("G4"));
    markCandidateTrain(noSecret);
    noSecret[ESECRETSTR].clear();
    setSeat(noSecret, EZENUM, QStringLiteral("0"));

    const QVector<QStringList> trains = {eligible, notCandidate, notSelected, noSecret};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2"),
                                                QStringLiteral("G4")});
    Analysis ana(trains, ctx);
    ana.initTrainTicketInfo();

    CandidateDateInfo info;
    QStringList messages;
    QVERIFY(ana.mayCandidate(stationMap(), QStringLiteral("2026-12-01"), ctx.seatTypes,
                             ctx.selectedTrainSet, messages, &info));
    QCOMPARE(int(info.train.size()), 1);
    QCOMPARE(info.train[0].trainCode, QStringLiteral("G1"));
    QCOMPARE(int(info.train[0].seatType.size()), 1);
    QVERIFY(messages.isEmpty());
}

// 空车次 / 空席别：不能越界，返回值必须是“没有可提交项”。
void AnalysisTest::emptyInputIsSafe()
{
    const QVector<QStringList> noTrains;
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("张三")};
    configureTrainPrio(ctx, true, false, false, false);
    configureSeatPrio(ctx, false, true, false, false, false);
    QStringList logs;
    ctx.log = [&logs](const QString &message) { logs.append(message); };

    Analysis ana(noTrains, ctx);
    std::pair<QString, QString> ticketStr;
    QVector<QPair<QString, QChar>> submitSeatType;
    QCOMPARE(ana.analysisTrain(ticketStr, submitSeatType, stationMap()), -1);
    QVERIFY(ticketStr.first.isEmpty());
    QVERIFY(ticketStr.second.isEmpty());
    QVERIFY(submitSeatType.isEmpty());
    QVERIFY(logs.isEmpty());

    ana.initTrainTicketInfo();
    QCOMPARE(ana.sufficientTicketPrioSelectTrain(stationMap()), -1);
    QCOMPARE(ana.strictTrainPrioSelectTrain(stationMap()), -1);
    QCOMPARE(ana.strictTravelTimePrioSelectTrain(stationMap()), -1);
    QCOMPARE(ana.strictStartTimePrioSelectTrain(stationMap(), QString(), ctx.seatTypes,
                                                ctx.selectedTrainSet, 1), -1);

    QStringList messages;
    QVERIFY(ana.trainSelectSeatType(0, true, ctx.seatTypes, 1, messages).isEmpty());
    QVERIFY(!ana.mayCandidate(stationMap(), QStringLiteral("2026-12-01"), ctx.seatTypes,
                              ctx.selectedTrainSet, messages, nullptr));

    QVector<std::pair<int, int>> seatVec;
    QCOMPARE(ana.analysisOneTrain(seatVec, stationMap(), QStringLiteral("G1"),
                                  ctx.seatTypes, 1), -1);
    QVERIFY(seatVec.isEmpty());

    // 有车次但一个席别都没勾：没有可提交的席位，同样返回 -1。
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("5"));
    core::SelectionContext noSeats;
    noSeats.passengers = QStringList{QStringLiteral("张三")};
    configureTrainPrio(noSeats, true, false, false, false);
    const QVector<QStringList> oneTrain = {train};
    Analysis noSeatAna(oneTrain, noSeats);
    QCOMPARE(noSeatAna.analysisTrain(ticketStr, submitSeatType, stationMap()), -1);
}

// 复用 tests/fixtures/ticket_normal.txt（56 字段的真实形状记录）跑一遍完整通路，
// 防止 initTrainTicketInfo 的列下标与真实数据格式脱节时只能靠线上抢票才发现。
void AnalysisTest::existingFixtureRecordIsSelectable()
{
    const QStringList record = readFixtureRecord(QStringLiteral("ticket_normal.txt"));
    QCOMPARE(int(record.size()), int(ETRAININFOMAX));
    QVERIFY(!record[ESECRETSTR].isEmpty());
    QCOMPARE(record[ESTATIONTRAINCODE], QStringLiteral("G101"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("商务座"), QStringLiteral("一等座"),
                                QStringLiteral("二等座"), QStringLiteral("硬座"),
                                QStringLiteral("硬卧"), QStringLiteral("软卧"),
                                QStringLiteral("软座"), QStringLiteral("无座"),
                                QStringLiteral("高级软卧"), QStringLiteral("优选一等座")};
    ctx.passengers = QStringList{QStringLiteral("张三")};
    ctx.allPassengers = QVector<core::Passenger>{
        makePassenger(QStringLiteral("张三"), QStringLiteral("1"),
                      QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
                      QStringLiteral("enc-zhang"))};
    const QString fixtureLabel = labelFor(record[ESTATIONTRAINCODE]);
    QVERIFY(fixtureLabel.startsWith(record[ESTATIONTRAINCODE]));
    ctx.selectedTrainSet = labelSet(QStringList{record[ESTATIONTRAINCODE]});
    ctx.selectedTrainList = labelList(QStringList{record[ESTATIONTRAINCODE]});
    configureTrainPrio(ctx, true, false, false, false);

    const QVector<QStringList> trains = {record};
    Analysis ana(trains, ctx);
    std::pair<QString, QString> ticketStr;
    QVector<QPair<QString, QChar>> submitSeatType;
    QCOMPARE(ana.analysisTrain(ticketStr, submitSeatType, stationMap()), 0);
    QCOMPARE(int(submitSeatType.size()), 1);
    QCOMPARE(submitSeatType[0].first, QStringLiteral("张三"));
    QVERIFY(!ticketStr.first.isEmpty());
    QVERIFY(!ticketStr.second.isEmpty());
}

void AnalysisTest::trainRowFiltersByTrainType()
{
    core::TrainRowRequest filter;
    filter.types = core::TrainTypeFilter::only({QChar('G')});

    const QVector<QStringList> trains = {makeTrain(QStringLiteral("G1")),
                                         makeTrain(QStringLiteral("D2"))};
    const core::TrainRowResult result =
        core::TrainRowBuilder::build(trains, stationMap(), filter);

    QCOMPARE(result.totalCount, 2);
    QCOMPARE(result.shownCount, 1);
    QCOMPARE(result.rows.size(), 1);
    QCOMPARE(result.rows.at(0).trainCode, QStringLiteral("G1"));
    // ECANWEBBUY 为 "Y"，空闲时要把可预订数报出来。
    QCOMPARE(result.bookableCount, 1);
}

// 旧实现的 TrainFilter::showTypes 是 256 长 bool 向量：空向量时 typeShown() 恒为 false，
// 所有车次被过滤掉。UI 侧 provider 没接线（返回空向量）就会得到空表格——把"界面没初始化"
// 变成了业务结果。空过滤器必须表示"全部显示"。
void AnalysisTest::trainTypeFilterEmptyMeansShowEverything()
{
    const QVector<QStringList> trains = {makeTrain(QStringLiteral("G1")),
                                         makeTrain(QStringLiteral("D2")),
                                         makeTrain(QStringLiteral("K3"))};

    core::TrainRowRequest filter;  // 默认构造 = 没有过滤器
    QVERIFY(filter.types.showsEverything());
    const core::TrainRowResult all =
        core::TrainRowBuilder::build(trains, stationMap(), filter);
    QCOMPARE(all.totalCount, 3);
    QCOMPARE(all.shownCount, 3);
    QCOMPARE(all.rows.size(), 3);

    // UI 侧布尔向量为空同样表示"全部显示"，而不是"全部隐藏"。
    core::TrainRowRequest fromEmpty;
    fromEmpty.types = core::TrainTypeFilter::fromVisibilityVector(QVector<bool>());
    QVERIFY(fromEmpty.types.showsEverything());
    QCOMPARE(core::TrainRowBuilder::build(trains, stationMap(), fromEmpty).shownCount, 3);

    // 全 true 的向量（主窗口的正常值）也等同于全部显示。
    QVector<bool> visible(128, true);
    core::TrainRowRequest fromAllTrue;
    fromAllTrue.types = core::TrainTypeFilter::fromVisibilityVector(visible);
    QVERIFY(fromAllTrue.types.showsEverything());

    // 只勾 G：其余车型都被隐藏，K/D 不再出现。
    QVector<bool> onlyG(128, false);
    onlyG['G'] = true;
    core::TrainRowRequest onlyGat;
    onlyGat.types = core::TrainTypeFilter::fromVisibilityVector(onlyG);
    QVERIFY(!onlyGat.types.isVisible(QChar('D')));
    QVERIFY(onlyGat.types.isVisible(QChar('G')));
    const core::TrainRowResult filtered =
        core::TrainRowBuilder::build(trains, stationMap(), onlyGat);
    QCOMPARE(filtered.shownCount, 1);
    QCOMPARE(filtered.rows.at(0).trainCode, QStringLiteral("G1"));

    // setVisible 可逆：隐藏后再放出来回到"全部显示"。
    core::TrainTypeFilter toggled = core::TrainTypeFilter::all();
    toggled.setVisible(QChar('K'), false);
    QVERIFY(!toggled.isVisible(QChar('K')));
    toggled.setVisible(QChar('K'), true);
    QVERIFY(toggled.showsEverything());
}

void AnalysisTest::trainRowHonoursStartHourWindow()
{
    core::TrainRowRequest filter = showAllTypes();
    filter.startHour = 9;
    filter.endHour = 12;

    const QVector<QStringList> trains = {makeTrain(QStringLiteral("G1"),
                                                   QStringLiteral("08:00"))};
    const core::TrainRowResult result =
        core::TrainRowBuilder::build(trains, stationMap(), filter);

    QCOMPARE(result.totalCount, 1);
    QCOMPARE(result.shownCount, 0);
    QVERIFY(result.rows.isEmpty());
}

void AnalysisTest::trainRowComputesCrossDayDays()
{
    core::TrainRowRequest filter = showAllTypes();

    const QVector<QStringList> trains = {makeTrain(QStringLiteral("G1"),
                                                   QStringLiteral("22:00"),
                                                   QStringLiteral("04:00"))};
    const core::TrainRowResult result =
        core::TrainRowBuilder::build(trains, stationMap(), filter);

    QCOMPARE(result.rows.size(), 1);
    // 22:00 出发、历时 04:00，到达是第二天 02:00。
    QCOMPARE(result.rows.at(0).spendDays, 1);
    QCOMPARE(result.rows.at(0).duration, QStringLiteral("04:00"));
}

void AnalysisTest::trainRowMarksCandidateSeats()
{
    core::TrainRowRequest filter = showAllTypes();
    QStringList train = makeTrain(QStringLiteral("G1"));
    markCandidateTrain(train);
    setSeat(train, EGGNUM, QStringLiteral("无"));

    const QVector<QStringList> trains = {train};
    const core::TrainRowResult result =
        core::TrainRowBuilder::build(trains, stationMap(), filter);
    QCOMPARE(result.rows.size(), 1);

    bool found = false;
    for (const core::TrainSeatCell &cell : result.rows.at(0).seats) {
        if (cell.bucket != core::PriceBucket::PremiumFirst) {
            continue;
        }
        found = true;
        QCOMPARE(cell.text, QStringLiteral("候补"));
        QVERIFY(cell.candidateAllowed);
        QVERIFY(cell.state == core::SeatAvailability::Candidate);
    }
    QVERIFY(found);
}

void AnalysisTest::trainRowParsesPriceAndKeepsDisplayMode()
{
    core::TrainRowRequest filter = showAllTypes();
    filter.showPrice = true;

    QStringList train = makeTrain(QStringLiteral("G1"));
    // 席别字母 "M"(一等座) + 价格 01200(角，即 120 元) + 余票 0500。
    train[EYPINFONEW] = QStringLiteral("M012000500");
    const QVector<QStringList> trains = {train};

    const core::TrainRowResult result =
        core::TrainRowBuilder::build(trains, stationMap(), filter);
    QCOMPARE(result.rows.size(), 1);

    bool found = false;
    for (const core::TrainSeatCell &cell : result.rows.at(0).seats) {
        if (cell.bucket != core::PriceBucket::First) {
            continue;
        }
        found = true;
        QVERIFY(cell.hasPrice);
        QCOMPARE(cell.price, 120.0);
        QVERIFY(cell.showPrice);
    }
    QVERIFY(found);
}

// core 不再知道"界面是不是在抢票"，只认"这次要不要算附加事实、要不要统计可预订数"。
// app 层把 grabMode/flowBusy 翻译成这两个开关：抢票中不算跨天历时与票价（会拖慢抢票），
// 也不汇总可预订车次；但仍然统计可预订数以外的统计都不做。
void AnalysisTest::trainRowRequestControlsExtrasAndBookableCount()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    // 票价串：'M'(一等座) + 12000 角 + 0500 余票。
    train[EYPINFONEW] = QStringLiteral("M012000500");
    const QVector<QStringList> trains = {train};

    // 默认：全都要。
    core::TrainRowRequest full = showAllTypes();
    QVERIFY(full.wantExtras);
    QVERIFY(full.wantBookableCount);
    const core::TrainRowResult fullResult =
        core::TrainRowBuilder::build(trains, stationMap(), full);
    QCOMPARE(fullResult.bookableCount, 1);
    QVERIFY(fullResult.rows.at(0).spendDays >= 0);
    QVERIFY(fullResult.rows.at(0).listable);
    bool hasPrice = false;
    for (const core::TrainSeatCell &cell : fullResult.rows.at(0).seats) {
        if (cell.hasPrice) {
            hasPrice = true;
        }
    }
    QVERIFY(hasPrice);

    // 不要附加事实：跨天历时不算、不进"已选车次"、不算票价。
    core::TrainRowRequest lean = showAllTypes();
    lean.wantExtras = false;
    const core::TrainRowResult leanResult =
        core::TrainRowBuilder::build(trains, stationMap(), lean);
    QCOMPARE(leanResult.rows.at(0).spendDays, -1);
    QVERIFY(!leanResult.rows.at(0).listable);
    for (const core::TrainSeatCell &cell : leanResult.rows.at(0).seats) {
        QVERIFY(!cell.hasPrice);
    }
    // 不要附加事实不等于不要可预订数：那是两个独立的开关。
    QCOMPARE(leanResult.bookableCount, 1);

    // 只要可预订数：汇总仍然算，但附加事实一律不做。
    core::TrainRowRequest countOnly = showAllTypes();
    countOnly.wantExtras = false;
    countOnly.wantBookableCount = false;
    const core::TrainRowResult countOnlyResult =
        core::TrainRowBuilder::build(trains, stationMap(), countOnly);
    QCOMPARE(countOnlyResult.bookableCount, 0);
    QCOMPARE(countOnlyResult.rows.at(0).spendDays, -1);
}

void AnalysisTest::trainRowSeparatesInvalidTrainsAndStripsRemark()
{
    core::TrainRowRequest filter = showAllTypes();

    QStringList normal = makeTrain(QStringLiteral("G1"));
    normal[ETEXTINFO] = QStringLiteral("08:00起售");
    QStringList controlled = makeTrain(QStringLiteral("G2"));
    controlled[ECONTROLLEDTRAINFLAG] = QStringLiteral("1");
    controlled[ETEXTINFO] = QStringLiteral("列车运行图调整");

    const QVector<QStringList> trains = {normal, controlled};
    const core::TrainRowResult result =
        core::TrainRowBuilder::build(trains, stationMap(), filter);

    QCOMPARE(result.rows.size(), 1);
    QCOMPARE(result.invalidRows.size(), 1);
    // 正常行的备注去掉尾部的“起售”，无效车次保留原文且不画按钮。
    QCOMPARE(result.rows.at(0).remark, QStringLiteral("08:00"));
    QCOMPARE(result.invalidRows.at(0).remark, QStringLiteral("列车运行图调整"));
    QVERIFY(!result.invalidRows.at(0).remarkShowsButton);
    QVERIFY(result.invalidRows.at(0).invalid);
}

void AnalysisTest::trainPrefixMappingFollowsNewNumbering()
{
    // 新版车次编排：X/G/T/K/D/C/S 为动车组，Z/N/V 普速，Y 旅游。
    const QVector<QChar> prefixes = {
        QLatin1Char('X'), QLatin1Char('G'), QLatin1Char('T'), QLatin1Char('K'),
        QLatin1Char('D'), QLatin1Char('C'), QLatin1Char('S'), QLatin1Char('Z'),
        QLatin1Char('N'), QLatin1Char('V'), QLatin1Char('Y'),
    };
    for (const QChar prefix : prefixes) {
        QVERIFY2(core::trainCategoryOf(prefix) != core::TrainCategory::Other,
                 qPrintable(QStringLiteral("字头 %1 没有分类").arg(prefix)));
        // 每个字头独立成组，筛选键就是字头本身。
        QCOMPARE(core::trainFilterKey(prefix), prefix);
    }

    // 未识别的字头与空车次都落到「其他」。
    QCOMPARE(core::trainFilterKey(QLatin1Char('L')), QLatin1Char('O'));
    QCOMPARE(core::trainFilterKey(QChar()), QLatin1Char('O'));
    QCOMPARE(core::trainCategoryOf(QLatin1Char('L')), core::TrainCategory::Other);

    // 「G 优先」在新版里必须同时覆盖 X。
    QVERIFY(core::isHighSpeed(QLatin1Char('X')));
    QVERIFY(core::isHighSpeed(QLatin1Char('G')));
    QVERIFY(!core::isHighSpeed(QLatin1Char('D')));
    QVERIFY(!core::isHighSpeed(QLatin1Char('Z')));
}

QTEST_GUILESS_MAIN(AnalysisTest)


#include "tst_analysis.moc"
