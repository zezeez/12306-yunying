#include <QtTest/QtTest>

#include <QDate>
#include <QFile>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QVariantMap>
#include <QVector>
#include <QIODevice>

#include <utility>
#include <limits>

#include "core/selection/analysis.h"
#include "core/selection/analysis_batch.h"
#include "core/selection/analysis_result.h"
#include "core/selection/train_row.h"
#include "core/selection/selection_context.h"
#include "core/domain/grab_setting.h"
#include "core/domain/candidate_info.h"
#include "core/domain/passenger.h"
#include "core/domain/order_limits.h"
#include "core/domain/passenger_type.h"
#include "core/domain/query_date.h"
#include "core/domain/train_description.h"
#include "core/domain/train_fields.h"
#include "core/domain/email_address.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/ticket_count.h"
#include "core/domain/train_prefix.h"
#include "core/protocol/train_row_fields.h"

// 车次/席别选择算法（src/core/selection/analysis.cpp）此前完全没有测试：
// 它决定「提交哪趟车、哪个席别、几张票、生成什么订单串」，
// 选错只会表现为抢票失败或下错单，类型系统一点忙也帮不上。
//
// 算法现在拆成三个单元（core::analysis::TrainSelector / SeatAllocator /
// SubmitFormatter），由 core::analysis::analyze 组合：输入是不可变的
// SelectionSnapshot，输出是显式的 AnalysisResult / CandidateResult。
// 算法只产出事实——
// 用了哪条规则、选了哪个席别、余票多少、为什么失败——
// 「余票充足的车次优先提交」这类句子由 app 层翻译，core 一概不管。
// 因此这里的断言也针对事实，而不是中文文案。
// 本文件只使用 corelib 暴露的类型与回调，不碰 GUI / 网络。
namespace {

using core::analysis::AnalysisEvent;
using core::analysis::SeatPick;

// 与 analysis.cpp 的 seatColumnIndex 同构：车次信息表里的席位列 = 枚举值 - EGGNUM。
int seatColumn(TrainInfoEnum seat)
{
    return int(seat) - int(EGGNUM);
}

// 车次身份：结构化键（core::TrainIdentifyKey），不是拼出来的串。
core::TrainIdentifyKey labelFor(const QString &trainCode)
{
    return core::trainLabel(trainCode, QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
}

QList<core::TrainIdentifyKey> labelList(const QStringList &trainCodes)
{
    QList<core::TrainIdentifyKey> labels;
    for (const QString &trainCode : trainCodes) {
        labels.append(labelFor(trainCode));
    }
    return labels;
}

QSet<core::TrainIdentifyKey> labelSet(const QStringList &trainCodes)
{
    QSet<core::TrainIdentifyKey> labels;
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

// 算法的新输入快照：车次行 + 选择上下文 + 车站表。
core::analysis::SelectionSnapshot snapshotOf(const QVector<QStringList> &trains,
                                             const core::SelectionContext &ctx,
                                             const core::StationCodeMap &map = stationMap())
{
    core::analysis::SelectionSnapshot snapshot;
    snapshot.trains = core::trainRowsFromLists(trains);
    snapshot.context = ctx;
    // 测试沿用旧的"按姓名填 ctx.passengers"写法；在这里一次性补成结构化身份，
    // 算法入口与生产一样只看 passengerItems，不用展示串反查人。
    if (snapshot.context.passengerItems.isEmpty() && !ctx.passengers.isEmpty()) {
        for (const QString &name : ctx.passengers) {
            const core::Passenger *full = nullptr;
            for (const core::Passenger &candidate : ctx.allPassengers) {
                if (candidate.passName == name) {
                    full = &candidate;
                    break;
                }
            }
            if (full) {
                snapshot.context.passengerItems.append(*full);
            } else {
                core::Passenger synthetic;
                synthetic.passName = name;
                snapshot.context.passengerItems.append(synthetic);
            }
        }
    }
    snapshot.stationMap = map;
    return snapshot;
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

// ——————————————————————————————————————————————————————————————
// 事实断言：算法给的是结构化事件，不是中文句子。
// ——————————————————————————————————————————————————————————————

int countEvents(const QVector<AnalysisEvent> &events, AnalysisEvent::Kind kind)
{
    int count = 0;
    for (const AnalysisEvent &event : events) {
        if (event.kind == kind) {
            ++count;
        }
    }
    return count;
}

const AnalysisEvent *findEvent(const QVector<AnalysisEvent> &events, AnalysisEvent::Kind kind)
{
    for (const AnalysisEvent &event : events) {
        if (event.kind == kind) {
            return &event;
        }
    }
    return nullptr;
}

// 某条规则是否被采用（车次规则 / 席别规则）。
bool usedTrainRule(const QVector<AnalysisEvent> &events, core::analysis::TrainRule rule)
{
    for (const AnalysisEvent &event : events) {
        if (event.kind == AnalysisEvent::Kind::TrainRuleApplied && event.trainRule == rule) {
            return true;
        }
    }
    return false;
}

bool usedSeatRule(const QVector<AnalysisEvent> &events, core::analysis::SeatRule rule)
{
    for (const AnalysisEvent &event : events) {
        if (event.kind == AnalysisEvent::Kind::SeatRuleApplied && event.seatRule == rule) {
            return true;
        }
    }
    return false;
}

// 单元级入口的测试替身。
//
// 算法拆成 TrainSelector / SeatAllocator / SubmitFormatter 三个单元之后，
// 组合入口 analyze() 只剩三个真正在生产里被调用的入口；这三个单元的入口
// 由这里包一层：先建余票矩阵，再交给对应单元。
core::analysis::SeatSelection pickSeats(const core::analysis::SelectionSnapshot &snapshot,
                                         int trainIndex, int passengerCount,
                                         const QList<QString> &seatTypes)
{
    return core::analysis::SeatAllocator::select(
        snapshot, core::analysis::buildTicketMatrix(snapshot.trains), trainIndex, passengerCount,
        seatTypes);
}

core::analysis::TrainSelection pickTrain(const core::analysis::SelectionSnapshot &snapshot,
                                          const QString &trainCode = QString(),
                                          std::optional<core::analysis::TrainRule> rule = std::nullopt)
{
    return core::analysis::TrainSelector::select(
        snapshot, core::analysis::buildTicketMatrix(snapshot.trains),
        core::analysis::TrainSelector::resolveRule(snapshot.context.grabSetting.trainPrio, rule),
        snapshot.context.seatTypes, snapshot.context.selectedTrainSet,
        snapshot.context.selectedPassengerCount(), trainCode);
}

core::analysis::SubmitInfo buildSubmit(const core::analysis::SelectionSnapshot &snapshot,
                                        int trainIndex, const QVector<SeatPick> &seats)
{
    return core::analysis::SubmitFormatter::build(
               snapshot, core::analysis::buildTicketMatrix(snapshot.trains), trainIndex, seats)
        .info;
}

// 是否取用了某个席别的票；ticketCount >= 0 时同时校验余票数。
bool pickedSeat(const QVector<SeatPick> &picks, const QString &name, int ticketCount = -1)
{
    for (const SeatPick &pick : picks) {
        if (pick.name != name) {
            continue;
        }
        if (ticketCount >= 0 && pick.ticketCount != ticketCount) {
            return false;
        }
        return true;
    }
    return false;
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
    void passengerEqualityIncludesPassType();
    void seatNameMappingMatchesColumnLayout();
    void seatCatalogIsConsistent();
    void seatCatalogLookupsUseConstantTimeIndexes();
    void seatCatalogDerivesSelectableNamesAndPriceOrder();
    void emailAddressNormalization();
    void seatSelectionIsIdempotentAndInitIsImplicit();
    void timeInRangeHonoursBothBoundaries();
    void timeInRangeSameHourUsesMinuteBounds();
    void timeInRangeWrapsAcrossMidnight();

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
    void sufficientTicketPrioPrefersTAndK();
    void sufficientTicketPrioOutranksStrictTrainPrio();
    void strictTrainPrioFollowsSelectionOrderAndPartialSubmit();
    void strictTrainPrioSkipsFrozenTrain();
    void trainRulesShareTheSameCandidateFilter();
    void ruleResolutionHasOnePath();
    void travelTimeShortPrioSelectsShortestEligible();
    void strictStartTimePrioFiltersByCodeOrSelection();
    void preferTimeRangePrioKeepsTrainsInsideWindow();
    void preferTimeRangePrioFallsBackWhenWindowIsEmpty();
    void analysisOneTrainHonoursPartialSubmit();
    void analysisTrainEndToEndUsesStrictTrainPrio();
    void trainPrefixMappingFollowsNewNumbering();
    void analysisTrainReturnsMinusOneWhenNothingIsBookable();

    void trainRowFiltersByTrainType();
    void trainRowFiltersBySameCityStation();
    void trainTypeFilterEmptyMeansShowEverything();
    void trainRowHonoursStartHourWindow();
    void trainRowComputesCrossDayDays();
    void trainRowRejectsPathologicalDurationInConstantTime();
    void controlledTrainNeverEntersTicketOrCandidateRows();
    void trainRowMarksCandidateSeats();
    void trainRowParsesPriceAndKeepsDisplayMode();
    void trainRowDongwoPriceLandsInSoftSleeperColumn();
    void trainRowRequestControlsExtrasAndBookableCount();
    void trainRowSeparatesInvalidTrainsAndStripsRemark();
    void analysisTrainSkipsFrozenTrains();
    void setAnalysisTrainReplacesTicketData();

    void generateSubmitTicketAllowsOnlyStudentPassengerType();
    void generateSubmitTicketConvertsChildPassengerType();
    void submitTicketRespectsStudentDateWindowAndKeepsRawOldPassengerType();
    void studentTicketDateWindowAndPurposeCodes();
    void studentTicketSeatRestrictionFiltersUnsupportedSeats();
    void studentTicketAllowsHardSeatAndHardSleeper();
    void passengerLimitPerOrderIsEnforced();
    // 同名同证件、不同票种的两条记录：只提交被选中的那条，证件/EncStr 不串。
    void submitFormatterMatchesPassengerByIdentityNotDisplayName();
    void noSeatSubmitCodeFallsBackToSecondClassOrHardSeat();
    void ticketCountSentinelsDescribeValueObject();
    void protocolTypeCodesAreDefinedInCore();
    void countTicketsSumsColumnsForRanking();
    void ticketTextMappingDistinguishesSoldOutFromUnavailable();

    void mayCandidateCollectsSeatCodes();
    void candidateAnalysisIsReplayableWithoutCallbacks();
    void batchTicketFirstSkipsCandidateWhenTrainSelected();
    void batchCandidateFirstSkipsTicketWhenCandidateFound();
    void batchRunsCandidateWhenTicketFindsNothing();
    void selectTicketRowsSeparatesBookableAndCandidate();
    void selectTicketRowsSkipsRowsMissingSecretKey();
    void mayCandidateHonoursForceCandidateAndSeatLimit();
    void mayCandidateSkipsTrainsThatAreNotEligible();

    void emptyInputIsSafe();
    void existingFixtureRecordIsSelectable();
    // M3：picks 非空但乘车人身份全部匹配失败时必须判失败，不得静默吞掉。
    void analysisFailsWhenPicksHaveNoMatchingPassenger();
};

// 同一证件号在 12306 里可以有多条不同票种的乘车人记录（如张三的成人票
// 与学生票）。operator== 若只比姓名+证件号，会把这两条误判成同一人，导致
// 按人去重/查找时丢掉其中一张票。票种必须参与判等。
void AnalysisTest::passengerEqualityIncludesPassType()
{
    const core::Passenger adult = makePassenger(
        QStringLiteral("张三"), QStringLiteral("1"),
        QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
        QStringLiteral("enc-adult"));
    const core::Passenger student = makePassenger(
        QStringLiteral("张三"), QStringLiteral("3"),
        QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
        QStringLiteral("enc-student"));

    QVERIFY(!(adult == student));
    QVERIFY(adult != student);

    // 其余字段不同、票种相同：仍判等（判等只看身份三要素）。
    const core::Passenger adultSame = makePassenger(
        QStringLiteral("张三"), QStringLiteral("1"),
        QStringLiteral("110101199001011234"), QStringLiteral("13900000000"),
        QStringLiteral("enc-other"));
    QVERIFY(adult == adultSame);
    QVERIFY(!(adult != adultSame));

    // 姓名不同 / 证件号不同：一如既往不等。
    QVERIFY(!(adult == makePassenger(
        QStringLiteral("李四"), QStringLiteral("1"),
        QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
        QStringLiteral("enc-li"))));
    QVERIFY(!(adult == makePassenger(
        QStringLiteral("张三"), QStringLiteral("1"),
        QStringLiteral("110101199909091234"), QStringLiteral("13800000000"),
        QStringLiteral("enc-other-id"))));
}

// 席别名 <-> 余票矩阵列号 <-> 提交码 的映射。以前这些函数是 analysis.cpp 里的
// 全局自由函数，现在是 SeatTypeCatalog 上的查询——映射只有一份事实来源。
void AnalysisTest::seatNameMappingMatchesColumnLayout()
{
    const QList<QString> names = {QStringLiteral("二等座"), QStringLiteral("一等座"),
                                  QStringLiteral("商务座"), QStringLiteral("无座"),
                                  QStringLiteral("其他")};
    const QVector<int> indices = core::SeatTypeCatalog::ticketIndexesOfNames(names);
    QCOMPARE(int(indices.size()), 5);
    QCOMPARE(indices[0], seatColumn(EZENUM));
    QCOMPARE(indices[1], seatColumn(EZYNUM));
    QCOMPARE(indices[2], seatColumn(ESWZNUM));
    QCOMPARE(indices[3], seatColumn(EWZNUM));
    QCOMPARE(indices[4], seatColumn(EQTNUM));
    // 列号本身也是对外契约（席别分配里返回的就是它）。
    QCOMPARE(seatColumn(EQTNUM), 2);
    QCOMPARE(seatColumn(EZENUM), 10);
    QCOMPARE(seatColumn(ESWZNUM), 12);

    QCOMPARE(core::SeatTypeCatalog::nameOfTicketIndex(seatColumn(EGGNUM)),
             QStringLiteral("优选一等座"));
    QCOMPARE(core::SeatTypeCatalog::nameOfTicketIndex(seatColumn(ESRRBNUM)),
             QStringLiteral("动卧"));
    QCOMPARE(core::SeatTypeCatalog::nameOfTicketIndex(int(EYPEX) - int(EGGNUM)),
             QStringLiteral("未知"));

    // 未知席别名被跳过，不能把后面的席别顶到错误的位置上。
    const QVector<int> mixedIndices = core::SeatTypeCatalog::ticketIndexesOfNames(
        {QStringLiteral("不存在"), QStringLiteral("二等座")});
    QCOMPARE(int(mixedIndices.size()), 1);
    QCOMPARE(mixedIndices[0], seatColumn(EZENUM));

    QCOMPARE(core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("动卧")), QChar('F'));
    QCOMPARE(core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("不存在")), QChar('0'));
    QCOMPARE(core::SeatTypeCatalog::nameOfSubmitCode(QChar('F')), QStringLiteral("动卧"));
    QCOMPARE(core::SeatTypeCatalog::nameOfSubmitCode(QChar('Z')), QStringLiteral("未知"));
    QCOMPARE(core::SeatTypeCatalog::submitCodeOfField(EZENUM), QChar('O'));
    QCOMPARE(core::SeatTypeCatalog::submitCodeOfField(EWZNUM), QChar('W'));
    QCOMPARE(core::SeatTypeCatalog::submitCodeOfField(EGGNUM), QChar('D'));

    // 席别名 → 列号 的可选版本：未登记返回空，而不是一个假的列号。
    QVERIFY(!core::SeatTypeCatalog::ticketIndexOfName(QStringLiteral("不存在")).has_value());
    QCOMPARE(core::SeatTypeCatalog::ticketIndexOfName(QStringLiteral("二等座")),
             std::optional<int>(seatColumn(EZENUM)));
}

// 三份名单（席别选择、余票字段、价格顺序）必须从同一张事实表派生。
//
// 以前它们各写一份：选择对话框硬编码 12 项（漏了「软座」，用户在界面上
// 勾不到），analysis.cpp 自建 13 个余票字段，价格顺序抄了三份（两份便宜
// 优先 + 一份贵优先）。这里锁住"派生出来的结果就是历史上那份"，任何一份
// 名单单独改动都会在这里露出来。
void AnalysisTest::seatCatalogDerivesSelectableNamesAndPriceOrder()
{
    // 1) 选择对话框的名单：13 项，「软座」在里面，次序 = 提交优先级。
    const QStringList selectable = core::SeatTypeCatalog::selectableSeatNames();
    const QStringList expectedSelect = {
        QStringLiteral("优选一等座"), QStringLiteral("一等座"),   QStringLiteral("二等座"),
        QStringLiteral("商务座"),   QStringLiteral("特等座"),   QStringLiteral("高级软卧"),
        QStringLiteral("软卧"),     QStringLiteral("动卧"),     QStringLiteral("硬卧"),
        QStringLiteral("软座"),     QStringLiteral("硬座"),     QStringLiteral("无座"),
        QStringLiteral("其他")};
    QCOMPARE(selectable, expectedSelect);
    QVERIFY(selectable.contains(QStringLiteral("软座")));

    // 2) 余票矩阵读的字段：有显示名的席别，13 个；EYBNUM 不在其中。
    const QVector<int> fields = core::SeatTypeCatalog::namedFields();
    QCOMPARE(int(fields.size()), 13);
    QVERIFY(!fields.contains(int(EYBNUM)));
    QVERIFY(fields.contains(int(ERZNUM)));   // 软座
    QVERIFY(fields.contains(int(ESRRBNUM))); // 动卧

    // 3) 价格顺序：由低到高 12 项，「其他」不参与。
    const QVector<int> cheap = core::SeatTypeCatalog::priceOrderIndexes();
    const QVector<int> expensive = core::SeatTypeCatalog::expensiveOrderIndexes();
    QCOMPARE(int(cheap.size()), 12);
    QCOMPARE(int(expensive.size()), 12);
    const QVector<int> expectedCheap = {
        seatColumn(EWZNUM),  // 无座
        seatColumn(EYZNUM),  // 硬座
        seatColumn(EZENUM),  // 二等座
        seatColumn(EZYNUM),  // 一等座
        seatColumn(EGGNUM),  // 优选一等座
        seatColumn(ERZNUM),  // 软座
        seatColumn(EYWNUM),  // 硬卧
        seatColumn(ETZNUM),  // 特等座
        seatColumn(ESWZNUM), // 商务座
        seatColumn(ERWNUM),  // 软卧
        seatColumn(EGRNUM),  // 高级软卧
        seatColumn(ESRRBNUM) // 动卧
    };
    QCOMPARE(cheap, expectedCheap);
    // 贵优先就是便宜优先的逆序——两份顺序同源，不再各抄一遍。
    for (int i = 0; i < cheap.size(); ++i) {
        QCOMPARE(expensive[cheap.size() - 1 - i], cheap[i]);
    }
}

// SeatTypeCatalog 是席别映射的唯一事实来源。名字、提交码、票价字母、价格档位、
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
        QCOMPARE(core::SeatTypeCatalog::submitCodeOfName(info.name), info.submitCode);
        QCOMPARE(core::SeatTypeCatalog::submitCodeOfField(field), info.submitCode);
        QCOMPARE(core::SeatTypeCatalog::nameOfSubmitCode(info.submitCode), info.name);
        QCOMPARE(core::SeatTypeCatalog::submitCodeOfTicketIndex(field - int(EGGNUM)),
                 info.submitCode);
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
    QCOMPARE(core::SeatTypeCatalog::submitCodeOfField(EGRNUM), QChar('6'));
    QCOMPARE(core::SeatTypeCatalog::byTicketIndex(seatColumn(EGRNUM))->submitCode, QChar('6'));
    QCOMPARE(core::SeatTypeCatalog::ticketColumnCount(), int(EYPEX) - int(EGGNUM));

    // 卧铺票价码分组以 12306 查票页 JS 为准：GR_ 收 6/A，RW_ 收 4/I，SRRB_ 收 F。
    // 本表把 RW_ 与 SRRB_ 合并成「软卧/动卧」一列，所以 F 必须与 4/I 同档。
    // 曾把 F 归到 DeluxeSoftSleeper，导致 D 字头动卧票价显示到「高级软卧」列。
    QCOMPARE(*core::SeatTypeCatalog::bucketOfPriceCode(QChar('6')),
             core::PriceBucket::DeluxeSoftSleeper);
    QCOMPARE(*core::SeatTypeCatalog::bucketOfPriceCode(QChar('A')),
             core::PriceBucket::DeluxeSoftSleeper);
    QCOMPARE(*core::SeatTypeCatalog::bucketOfPriceCode(QChar('4')),
             core::PriceBucket::SoftSleeper);
    QCOMPARE(*core::SeatTypeCatalog::bucketOfPriceCode(QChar('I')),
             core::PriceBucket::SoftSleeper);
    QCOMPARE(*core::SeatTypeCatalog::bucketOfPriceCode(QChar('F')),
             core::PriceBucket::SoftSleeper);
    QCOMPARE(*core::SeatTypeCatalog::bucketOfPriceCode(QChar('3')),
             core::PriceBucket::HardSleeper);
    QCOMPARE(*core::SeatTypeCatalog::bucketOfPriceCode(QChar('J')),
             core::PriceBucket::HardSleeper);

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

// 五个查询都改为预建索引：事实表只在构建索引时遍历一次，查询本身不扫描。
// 这里把"索引和线性查找等价"钉死：全表每一行都能从五种身份反查回来，
// 而空键、越界键与未知键都不可能误命中某一行。
void AnalysisTest::seatCatalogLookupsUseConstantTimeIndexes()
{
    for (const core::SeatTypeInfo &row : core::SeatTypeCatalog::all()) {
        const int field = int(row.field);
        QVERIFY(field >= int(EGGNUM) && field < int(EYPEX));
        const int ticket = field - int(EGGNUM);
        QCOMPARE(core::SeatTypeCatalog::byField(field), &row);
        QCOMPARE(core::SeatTypeCatalog::byTicketIndex(ticket), &row);

        if (row.name.isEmpty()) {
            // EYBNUM 是无名占位列：字段/矩阵列能查到，名字和码查不到。
            QVERIFY(row.submitCode.isNull());
            QVERIFY(row.priceCode.isNull());
            QCOMPARE(core::SeatTypeCatalog::byName(QString()), nullptr);
            QCOMPARE(core::SeatTypeCatalog::bySubmitCode(QChar()), nullptr);
            QCOMPARE(core::SeatTypeCatalog::byPriceCode(QChar()), nullptr);
            continue;
        }
        QVERIFY(!row.submitCode.isNull());
        QVERIFY(!row.priceCode.isNull());
        QCOMPARE(core::SeatTypeCatalog::byName(row.name), &row);
        QCOMPARE(core::SeatTypeCatalog::bySubmitCode(row.submitCode), &row);
        QCOMPARE(core::SeatTypeCatalog::byPriceCode(row.priceCode), &row);
    }

    QCOMPARE(core::SeatTypeCatalog::byField(int(EGGNUM) - 1), nullptr);
    QCOMPARE(core::SeatTypeCatalog::byField(int(EYPEX)), nullptr);
    QCOMPARE(core::SeatTypeCatalog::byTicketIndex(-1), nullptr);
    QCOMPARE(core::SeatTypeCatalog::byTicketIndex(
                 core::SeatTypeCatalog::ticketColumnCount()), nullptr);
    QCOMPARE(core::SeatTypeCatalog::byName(QStringLiteral("不存在的席别")), nullptr);
    QCOMPARE(core::SeatTypeCatalog::bySubmitCode(QLatin1Char('Z')), nullptr);
    QCOMPARE(core::SeatTypeCatalog::byPriceCode(QLatin1Char('Z')), nullptr);

    // 索引指向事实表里的同一行，重复查询不会构造临时行或换答案。
    const core::SeatTypeInfo *second = core::SeatTypeCatalog::byName(QStringLiteral("二等座"));
    QVERIFY(second != nullptr);
    for (int i = 0; i < 100; ++i) {
        QCOMPARE(core::SeatTypeCatalog::byName(QStringLiteral("二等座")), second);
        QCOMPARE(core::SeatTypeCatalog::bySubmitCode(QLatin1Char('O')), second);
        QCOMPARE(core::SeatTypeCatalog::byPriceCode(QLatin1Char('O')), second);
        QCOMPARE(core::SeatTypeCatalog::byField(int(EZENUM)), second);
        QCOMPARE(core::SeatTypeCatalog::byTicketIndex(seatColumn(EZENUM)), second);
    }
}

// 旧实现的 trainSelectSeatType 会就地扣减余票矩阵，同一份解析结果第二次调用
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
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    // 不需要任何显式初始化：入口自己保证矩阵就绪。
    const core::analysis::SeatSelection first =
        pickSeats(snapshot, 0, 3, ctx.seatTypes);
    QCOMPARE(int(first.picks.size()), 1);
    QCOMPARE(first.picks[0].column, seatColumn(EZYNUM));
    QCOMPARE(first.picks[0].taken, 3);

    // 第二次结果必须与第一次完全一致（不再"消耗"余票）。
    const core::analysis::SeatSelection second =
        pickSeats(snapshot, 0, 3, ctx.seatTypes);
    QCOMPARE(int(second.picks.size()), int(first.picks.size()));
    for (int i = 0; i < int(first.picks.size()); ++i) {
        QCOMPARE(second.picks[i].column, first.picks[i].column);
        QCOMPARE(second.picks[i].taken, first.picks[i].taken);
    }

    // 越界索引不再踩矩阵（旧实现会直接 operator[] 越界）。
    QVERIFY(pickSeats(snapshot, 99, 1, ctx.seatTypes).picks.isEmpty());
    QVERIFY(pickSeats(snapshot, -1, 1, ctx.seatTypes).picks.isEmpty());
}

// analysis.cpp —— 起始分钟/结束分钟都是闭区间，跨小时时中间整点直接放行。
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

// analysis.cpp —— 起止在同一小时时只看分钟。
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

// M4：区间规则下沉到 core/domain/time_window.h，22:00-01:00 现在按跨日
// [22:00, 24:00) ∪ [00:00, 01:00] 判断，不再因为线性首尾比较而永远为空。
void AnalysisTest::timeInRangeWrapsAcrossMidnight()
{
    const TrainPrioSetting prio = timeRangePrio(22, 0, 1, 0);
    QVERIFY(!core::timeInRange(prio, 21, 59));
    QVERIFY(core::timeInRange(prio, 23, 0));
    QVERIFY(core::timeInRange(prio, 0, 30));
    QVERIFY(core::timeInRange(prio, 1, 0));
    QVERIFY(!core::timeInRange(prio, 1, 1));
}

// 按用户勾选顺序取席别，够人数就停。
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
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 3, ctx.seatTypes);

    QCOMPARE(int(selection.picks.size()), 2);
    QCOMPARE(selection.picks[0].column, seatColumn(EZENUM));
    QCOMPARE(selection.picks[0].taken, 1);
    QCOMPARE(selection.picks[1].column, seatColumn(EZYNUM));
    QCOMPARE(selection.picks[1].taken, 2);
    // 事实：采用了"按勾选顺序"这条规则。
    QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::SelectedOrder));
    // 事实：取到二等座 1 张、一等座 5 张。
    QVERIFY(pickedSeat(selection.picks, QStringLiteral("二等座"), 1));
    QVERIFY(pickedSeat(selection.picks, QStringLiteral("一等座"), 5));
    // 事实：票够，不会有"余票不足"事件。
    QCOMPARE(countEvents(selection.events, AnalysisEvent::Kind::SeatTakesInsufficient), 0);
}

// 所有席别加起来也不够时保留已选部分并给出提示（余票不足提交）。
void AnalysisTest::strictSeatTypePrioReportsInsufficientTickets()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("1"));
    setSeat(train, EZYNUM, QStringLiteral("1"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    configureSeatPrio(ctx, false, true, false, false, false);

    const QVector<QStringList> trains = {train};
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 5, ctx.seatTypes);

    QCOMPARE(int(selection.picks.size()), 2);
    QCOMPARE(selection.picks[0].taken + selection.picks[1].taken, 2);
    QCOMPARE(countEvents(selection.events, AnalysisEvent::Kind::SeatTakesInsufficient), 1);
}

// 先取余票最多的席别，剩余人数再按勾选顺序补第二个席别。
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

        const QVector<QStringList> trains = {train};
        const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
        const core::analysis::SeatSelection selection =
            pickSeats(snapshot, 0, 5, ctx.seatTypes);

        QCOMPARE(int(selection.picks.size()), 1);
        QCOMPARE(selection.picks[0].column, seatColumn(ESWZNUM));
        QCOMPARE(selection.picks[0].taken, 5);
        QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::SufficientFirst));
        QVERIFY(pickedSeat(selection.picks, QStringLiteral("商务座"), 9));
    }
    {
        QStringList train = makeTrain(QStringLiteral("G2"));
        setSeat(train, EZENUM, QStringLiteral("2"));
        setSeat(train, EZYNUM, QStringLiteral("4"));

        core::SelectionContext ctx;
        ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
        configureSeatPrio(ctx, true, false, false, false, false);

        const QVector<QStringList> trains = {train};
        const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
        const core::analysis::SeatSelection selection =
            pickSeats(snapshot, 0, 5, ctx.seatTypes);

        // 一等座 4 张全拿，再补 1 张二等座。
        QCOMPARE(int(selection.picks.size()), 2);
        QCOMPARE(selection.picks[0].column, seatColumn(EZYNUM));
        QCOMPARE(selection.picks[0].taken, 4);
        QCOMPARE(selection.picks[1].column, seatColumn(EZENUM));
        QCOMPARE(selection.picks[1].taken, 1);
    }
}

// 价格从低到高（无座、硬座、二等座、一等座……）。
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
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 3, ctx.seatTypes);

    QCOMPARE(int(selection.picks.size()), 2);
    QCOMPARE(selection.picks[0].column, seatColumn(EZENUM));
    QCOMPARE(selection.picks[0].taken, 1);
    QCOMPARE(selection.picks[1].column, seatColumn(EZYNUM));
    QCOMPARE(selection.picks[1].taken, 2);
    QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::CheapestFirst));
}

// 价格从高到低（动卧、高级软卧、软卧、商务座……）。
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
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 3, ctx.seatTypes);

    QCOMPARE(int(selection.picks.size()), 1);
    QCOMPARE(selection.picks[0].column, seatColumn(ESWZNUM));
    QCOMPARE(selection.picks[0].taken, 3);
    QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::MostExpensiveFirst));
}

// “余票充足”= 显示为“有”(kPlenty)，此时按人数一次提交。
void AnalysisTest::priceLowWhenSufficientSubmitsWholePassengerCount()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("有"));
    setSeat(train, EZYNUM, QStringLiteral("5"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("一等座"), QStringLiteral("二等座")};
    configureSeatPrio(ctx, false, false, false, false, true);

    const QVector<QStringList> trains = {train};
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 5, ctx.seatTypes);

    QCOMPARE(int(selection.picks.size()), 1);
    QCOMPARE(selection.picks[0].column, seatColumn(EZENUM));
    QCOMPARE(selection.picks[0].taken, 5);
    QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::CheapestWhenSufficient));
    // kPlenty 就是 12306 的“有”（充足）。
    QVERIFY(pickedSeat(selection.picks, QStringLiteral("二等座"),
                       core::TicketCount::kPlenty));
}

// 没有“有”的席别时退回“余票最多的席别优先”。
void AnalysisTest::priceLowWhenSufficientFallsBackToSufficient()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("2"));
    setSeat(train, EZYNUM, QStringLiteral("4"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    configureSeatPrio(ctx, false, false, false, false, true);

    const QVector<QStringList> trains = {train};
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 3, ctx.seatTypes);

    QCOMPARE(int(selection.picks.size()), 1);
    QCOMPARE(selection.picks[0].column, seatColumn(EZYNUM));
    QCOMPARE(selection.picks[0].taken, 3);
    // 事实：先声明"余票充足时价格低优先"，退回时再声明一次"余票充足优先"。
    QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::CheapestWhenSufficient));
    QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::SufficientFirst));
}

// 规则判定顺序：余票充足 > 按勾选顺序 > 价格。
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
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 3, ctx.seatTypes);

    // 余票充足优先会选余票多的一等座；若按勾选顺序则会先拿二等座。
    QCOMPARE(int(selection.picks.size()), 1);
    QCOMPARE(selection.picks[0].column, seatColumn(EZYNUM));
    QCOMPARE(selection.picks[0].taken, 3);
    QVERIFY(usedSeatRule(selection.events, core::analysis::SeatRule::SufficientFirst));
    QVERIFY(!usedSeatRule(selection.events, core::analysis::SeatRule::SelectedOrder));

    // 只开“按勾选顺序 + 价格低”：勾选顺序优先，选二等座。
    core::SelectionContext strictCtx;
    strictCtx.seatTypes = ctx.seatTypes;
    configureSeatPrio(strictCtx, false, true, true, false, false);
    const core::analysis::SelectionSnapshot strictSnapshot = snapshotOf(trains, strictCtx);
    const core::analysis::SeatSelection strictSelection =
        pickSeats(strictSnapshot, 0, 3, strictCtx.seatTypes);
    QCOMPARE(int(strictSelection.picks.size()), 2);
    QCOMPARE(strictSelection.picks[0].column, seatColumn(EZENUM));
    QCOMPARE(strictSelection.picks[0].taken, 1);
}

// 在“已选车次”里挑余票总数最多的那趟。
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
        QCOMPARE(pickTrain(snapshotOf(trains, threePassengers)).index, 1);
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
        const core::analysis::TrainSelection selection =
            pickTrain(snapshotOf(trains, tenPassengers));
        QCOMPARE(selection.index, -1);
        QCOMPARE(selection.failure, core::analysis::FailureReason::NotEnoughTicket);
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
        QCOMPARE(pickTrain(snapshotOf(trains, tenPassengersPartial)).index, 1);
    }
    {
        // 未勾选的车次再多的票也不参与。
        core::SelectionContext onlyD3 = ctx;
        onlyD3.passengers = QStringList{QStringLiteral("a")};
        onlyD3.selectedTrainSet = labelSet(QStringList{QStringLiteral("D3")});
        QCOMPARE(pickTrain(snapshotOf(trains, onlyD3)).index, 2);
    }
}

// preferG 先只放行 G 字头，没有 G 时整轮重来（不带条件再来一轮）。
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

    QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 1);

    core::SelectionContext preferG = ctx;
    preferG.grabSetting.trainPrio.preferGPrio = true;
    QCOMPARE(pickTrain(snapshotOf(trains, preferG)).index, 0);

    // X 字头与 G 同属高铁，也应被优先选中。
    QStringList x7 = makeTrain(QStringLiteral("X7"));
    setSeat(x7, EZENUM, QStringLiteral("5"));
    QStringList d8 = makeTrain(QStringLiteral("D8"));
    setSeat(d8, EZENUM, QStringLiteral("9"));
    const QVector<QStringList> xTrains = {x7, d8};
    core::SelectionContext preferX = ctx;
    preferX.selectedTrainSet = labelSet(QStringList{QStringLiteral("X7"), QStringLiteral("D8")});
    preferX.grabSetting.trainPrio.preferGPrio = true;
    QCOMPARE(pickTrain(snapshotOf(xTrains, preferX)).index, 0);

    // 没有 G 字头时第二轮不再过滤，选票最多的那趟。
    QStringList d3 = makeTrain(QStringLiteral("D3"));
    setSeat(d3, EZENUM, QStringLiteral("9"));
    QStringList c4 = makeTrain(QStringLiteral("C4"));
    setSeat(c4, EZENUM, QStringLiteral("2"));
    const QVector<QStringList> noGTrains = {d3, c4};
    core::SelectionContext noG = preferG;
    noG.selectedTrainSet = labelSet(QStringList{QStringLiteral("D3"), QStringLiteral("C4")});
    QCOMPARE(pickTrain(snapshotOf(noGTrains, noG)).index, 0);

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
    QCOMPARE(pickTrain(snapshotOf(mixed, shortG)).index, -1);
}

// preferDPrio 沿用历史键名，现在只放行 T/K 字头；D 不再算偏好车次。
void AnalysisTest::sufficientTicketPrioPrefersTAndK()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("9"));
    QStringList t2 = makeTrain(QStringLiteral("T2"));
    setSeat(t2, EZENUM, QStringLiteral("5"));

    const QVector<QStringList> trains = {g1, t2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("T2")});
    configureTrainPrio(ctx, true, false, false, false);

    QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 0);

    ctx.grabSetting.trainPrio.preferDPrio = true;
    QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 1);

    // K 字头与 T 同属偏好车次。
    QStringList k3 = makeTrain(QStringLiteral("K3"));
    setSeat(k3, EZENUM, QStringLiteral("5"));
    const QVector<QStringList> kTrains = {g1, k3};
    core::SelectionContext preferK = ctx;
    preferK.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("K3")});
    QCOMPARE(pickTrain(snapshotOf(kTrains, preferK)).index, 1);

    // D 字头已不在偏好内：第一轮全被过滤，第二轮不带条件回落到余票最多的 G1。
    QStringList d4 = makeTrain(QStringLiteral("D4"));
    setSeat(d4, EZENUM, QStringLiteral("9"));
    const QVector<QStringList> dTrains = {g1, d4};
    core::SelectionContext preferD = ctx;
    preferD.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("D4")});
    QCOMPARE(pickTrain(snapshotOf(dTrains, preferD)).index, 0);
}

// 车次规则也是链式优先级，余票充足规则排最前。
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

    const core::analysis::AnalysisResult both = core::analysis::analyze(snapshotOf(trains, ctx));
    QCOMPARE(both.train.index, 0);
    QVERIFY(usedTrainRule(both.events, core::analysis::TrainRule::SufficientTicket));

    // 关掉余票充足规则后按勾选顺序：G2 虽然票少但排第一且够 3 人。
    ctx.grabSetting.trainPrio.sufficientTicketPrio = false;
    const core::analysis::AnalysisResult strictOnly =
        core::analysis::analyze(snapshotOf(trains, ctx));
    QCOMPARE(strictOnly.train.index, 1);
    QVERIFY(usedTrainRule(strictOnly.events, core::analysis::TrainRule::SelectedOrder));
}

// 按 selectedTrainList 顺序，第一趟票够的就走；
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
        QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 1);
    }
    {
        // G1 排第一但只有 1 张票，继续看 G2。
        ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
        QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 1);
    }
    {
        // 10 人时谁都凑不齐：partialSubmit=false 返回 -1。
        ctx.passengers = QStringList{QStringLiteral("a"), QStringLiteral("b"),
                                     QStringLiteral("c"), QStringLiteral("d"),
                                     QStringLiteral("e"), QStringLiteral("f"),
                                     QStringLiteral("g"), QStringLiteral("h"),
                                     QStringLiteral("i"), QStringLiteral("j")};
        ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G2"), QStringLiteral("G1")});
        QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, -1);

        // 同样的输入打开 partialSubmit：挑票最多的 G2。
        ctx.grabSetting.ticketSetting.partialSubmit = true;
        QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 1);
    }
}

// 冻结车次按值集合传入，不通过回调查询外部状态。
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

    ctx.frozenTrains = labelSet(QStringList{QStringLiteral("G2")});
    QVERIFY(ctx.trainFrozen(labelFor(QStringLiteral("G2"))));
    QVERIFY(!ctx.trainFrozen(labelFor(QStringLiteral("G1"))));

    QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 0);
    // 同一份快照可重放：没有回调和外部状态，两次结果必须一致。
    QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 0);

    // 只选了被冻结的车：没有可提交项。
    core::SelectionContext frozenOnly = ctx;
    frozenOnly.selectedTrainSet = labelSet(QStringList{QStringLiteral("G2")});
    frozenOnly.selectedTrainList = labelList(QStringList{QStringLiteral("G2")});
    frozenOnly.passengers = QStringList{QStringLiteral("a")};
    QCOMPARE(pickTrain(snapshotOf(trains, frozenOnly)).index, -1);
}

// 四条车次规则共享同一条候选过滤流水线：空行、冻结车次、未勾选、车次号。
//
// 以前每条规则各抄了一遍这几步前置判断，抄漏一处就等于这条规则与别的规则
// 行为不一致。这里对四条规则逐一断言：没勾选的车次票再多也不选，
// 被冻结的车次票再多也不选——只有通过过滤的那一趟能被选中。
void AnalysisTest::trainRulesShareTheSameCandidateFilter()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("9")); // 票最多，但用户没勾选
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("9")); // 票最多，但被冻结
    QStringList g3 = makeTrain(QStringLiteral("G3"));
    setSeat(g3, EZENUM, QStringLiteral("1"));

    const QVector<QStringList> trains = {g1, g2, g3};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G2"), QStringLiteral("G3")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G2"), QStringLiteral("G3")});
    ctx.grabSetting.ticketSetting.partialSubmit = false;
    ctx.frozenTrains = labelSet(QStringList{QStringLiteral("G2")});

    const QList<core::analysis::TrainRule> rules = {
        core::analysis::TrainRule::SufficientTicket,
        core::analysis::TrainRule::SelectedOrder,
        core::analysis::TrainRule::ShortestTravel,
        core::analysis::TrainRule::EarliestDeparture};
    for (core::analysis::TrainRule rule : rules) {
        const core::analysis::TrainSelection selection =
            pickTrain(snapshotOf(trains, ctx), QString(), rule);
        QCOMPARE(selection.rule, rule);
        QCOMPARE(selection.index, 2); // 只有 G3 通过过滤
    }
}

// 车次规则只有一条解析路径。
//
// 旧实现里 selectTrain 与 analyze 的前置判断分叉：同一个配置（四条规则
// 都没开），前者判"没选到"，后者回落到"余票充足优先"，两个入口两个结果。
// 现在只有 TrainSelector::resolveRule 一条路径，组合入口与单元入口必然一致。
void AnalysisTest::ruleResolutionHasOnePath()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("9"));
    QStringList g2 = makeTrain(QStringLiteral("G2"));
    setSeat(g2, EZENUM, QStringLiteral("2"));

    const QVector<QStringList> trains = {g1, g2};
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1"), QStringLiteral("G2")});
    // 四条车次规则一条都没开。
    configureTrainPrio(ctx, false, false, false, false);

    // 唯一那条路径：回落到「余票充足优先」——G1 票最多。
    const core::analysis::TrainSelection selection = pickTrain(snapshotOf(trains, ctx));
    QCOMPARE(selection.rule, core::analysis::TrainRule::SufficientTicket);
    QCOMPARE(selection.index, 0);

    // 组合入口走的是同一条路径，结果必须一致。
    const core::analysis::AnalysisResult result = core::analysis::analyze(snapshotOf(trains, ctx));
    QCOMPARE(result.trainRule, core::analysis::TrainRule::SufficientTicket);
    QCOMPARE(result.train.index, 0);
}

// 票够的车次里选历时最短的；都不够时按 partialSubmit 回退。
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
        QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 1);
    }
    {
        // 冻结最短的那趟，退到第二短的 G1。
        core::SelectionContext frozen = ctx;
        frozen.frozenTrains = labelSet(QStringList{QStringLiteral("G2")});
        QCOMPARE(pickTrain(snapshotOf(trains, frozen)).index, 0);
    }
    {
        // 10 人时没人够票：partialSubmit 关 -> -1，开 -> 票最多的 G1。
        QStringList ten;
        for (int i = 0; i < 10; ++i) {
            ten.append(QStringLiteral("p%1").arg(i));
        }
        core::SelectionContext tenStrict = ctx;
        tenStrict.passengers = ten;
        QCOMPARE(pickTrain(snapshotOf(trains, tenStrict)).index, -1);

        core::SelectionContext tenPartial = tenStrict;
        tenPartial.grabSetting.ticketSetting.partialSubmit = true;
        QCOMPARE(pickTrain(snapshotOf(trains, tenPartial)).index, 0);
    }
}

// 指定车次号时按车次号过滤，否则按已选车次集合。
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

    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const auto byDeparture = [&snapshot](const QString &trainCode) {
        return pickTrain(snapshot, trainCode,
                                           core::analysis::TrainRule::EarliestDeparture);
    };
    QCOMPARE(byDeparture(QString()).index, 1);
    // 指定 G3：即使它没被勾选、票最多，也按车次号命中。
    QCOMPARE(byDeparture(QStringLiteral("G3")).index, 2);
    QCOMPARE(byDeparture(QStringLiteral("G9")).index, -1);

    // 10 人：partialSubmit 关 -> -1；开 -> 已选车里票最多的 G2。
    core::SelectionContext tenStrict = ctx;
    QStringList ten;
    for (int i = 0; i < 10; ++i) {
        ten.append(QStringLiteral("p%1").arg(i));
    }
    tenStrict.passengers = ten;
    const core::analysis::SelectionSnapshot tenSnapshot = snapshotOf(trains, tenStrict);
    QCOMPARE(pickTrain(tenSnapshot, QString(),
                                         core::analysis::TrainRule::EarliestDeparture)
                 .index,
             -1);

    tenStrict.grabSetting.ticketSetting.partialSubmit = true;
    const core::analysis::SelectionSnapshot partialSnapshot = snapshotOf(trains, tenStrict);
    QCOMPARE(pickTrain(partialSnapshot, QString(),
                                         core::analysis::TrainRule::EarliestDeparture)
                 .index,
             1);

    // 冻结 G2 后，已选车里没有够票的。
    core::SelectionContext frozen = ctx;
    frozen.frozenTrains = labelSet(QStringList{QStringLiteral("G2")});
    const core::analysis::SelectionSnapshot frozenSnapshot = snapshotOf(trains, frozen);
    QCOMPARE(pickTrain(frozenSnapshot, QString(),
                                         core::analysis::TrainRule::EarliestDeparture)
                 .index,
             -1);
}

// 优先时间段过滤：边界包含、按 ESTARTTIME 的 HH:MM 解析。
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

    // 08:29 / 12:16 票更多但都在窗口外；窗口内先命中的是 08:30。
    QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 1);
}

// 窗口内没有车时整轮重来，不会直接判无票。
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

    QCOMPARE(pickTrain(snapshotOf(trains, ctx)).index, 0);
}

// 中转查询用的“就这一趟车”入口，同样受 partialSubmit 影响。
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
        const core::analysis::AnalysisResult result = core::analysis::analyzeSingleTrain(
            snapshotOf(trains, ctx), QStringLiteral("G5"), ctx.seatTypes, 2);
        QCOMPARE(result.train.index, 1);
        QCOMPARE(int(result.seatPicks.size()), 1);
        QCOMPARE(result.seatPicks[0].column, seatColumn(EZENUM));
        QCOMPARE(result.seatPicks[0].taken, 2);
    }
    {
        // partialSubmit=false 且人数超过余票：不选车，也就没有席别。
        core::SelectionContext strict = ctx;
        strict.grabSetting.ticketSetting.partialSubmit = false;
        const core::analysis::AnalysisResult result = core::analysis::analyzeSingleTrain(
            snapshotOf(trains, strict), QStringLiteral("G5"), strict.seatTypes, 3);
        QCOMPARE(result.train.index, -1);
        QVERIFY(result.seatPicks.isEmpty());
    }
    {
        // 默认 partialSubmit=true：票不够也返回车次，交给上层决定。
        const core::analysis::AnalysisResult result = core::analysis::analyzeSingleTrain(
            snapshotOf(trains, ctx), QStringLiteral("G5"), ctx.seatTypes, 3);
        QCOMPARE(result.train.index, 1);
    }
    {
        const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
        QCOMPARE(core::analysis::analyzeSingleTrain(snapshot, QStringLiteral("G9"), ctx.seatTypes, 1)
                     .train.index,
                 -1);
        QCOMPARE(core::analysis::analyzeSingleTrain(snapshot, QStringLiteral("G1"), ctx.seatTypes, 1)
                     .train.index,
                 -1);
    }
}

// 车次选择 + 席别选择 + 提交串生成 的整条通路。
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

    const core::analysis::AnalysisResult result =
        core::analysis::analyze(snapshotOf(trains, ctx));
    QCOMPARE(result.train.index, 1);

    const QVector<QPair<QString, QChar>> &submitSeatType = result.submit.seatTypes;
    QCOMPARE(int(submitSeatType.size()), 2);
    QCOMPARE(submitSeatType[0].first, QStringLiteral("张三"));
    QCOMPARE(submitSeatType[0].second, QChar('O'));
    QCOMPARE(submitSeatType[1].first, QStringLiteral("李四"));
    QCOMPARE(submitSeatType[1].second, QChar('O'));
    QVERIFY(!result.submit.submitTicketInfo.isEmpty());
    QVERIFY(!result.submit.oldPassengerTicketInfo.isEmpty());

    // 事实：按勾选顺序选的车次、选中的车次号、提交串已生成。
    QVERIFY(usedTrainRule(result.events, core::analysis::TrainRule::SelectedOrder));
    const AnalysisEvent *trainEvent =
        findEvent(result.events, AnalysisEvent::Kind::TrainSelected);
    QVERIFY(trainEvent);
    QCOMPARE(trainEvent->trainCode, QStringLiteral("G2"));
    QCOMPARE(countEvents(result.events, AnalysisEvent::Kind::SubmitInfoGenerated), 1);
    // 票够时不会出现"余票不足提交"的事实。
    QCOMPARE(countEvents(result.events, AnalysisEvent::Kind::SeatTakesInsufficient), 0);
}

// 没有可订车次时返回 -1，不写提交串、不产生任何事实。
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

    const core::analysis::AnalysisResult result =
        core::analysis::analyze(snapshotOf(trains, ctx));
    QCOMPARE(result.train.index, -1);
    QVERIFY(!result.hasSelectedTrain());
    QVERIFY(result.submit.submitTicketInfo.isEmpty());
    QVERIFY(result.submit.oldPassengerTicketInfo.isEmpty());
    QVERIFY(result.submit.seatTypes.isEmpty());
    QVERIFY(result.events.isEmpty());
    QCOMPARE(result.failure, core::analysis::FailureReason::NotEnoughTicket);
}

// 冻结车次不参与，也不产生"已选中"的事实。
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

    ctx.frozenTrains = labelSet(QStringList{QStringLiteral("G1")});
    QVERIFY(ctx.trainFrozen(labelFor(QStringLiteral("G1"))));

    const core::analysis::AnalysisResult result =
        core::analysis::analyze(snapshotOf(trains, ctx));
    QCOMPARE(result.train.index, -1);
    QVERIFY(result.submit.submitTicketInfo.isEmpty());
    QVERIFY(result.events.isEmpty());
}

// 换一批车次后必须重算余票表，不能沿用上一批的缓存。
// 现在快照是不可变值：换车次就是换一份快照，不存在"忘了刷新"的可能。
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

    const QVector<QStringList> firstTrains = {g1};
    const core::analysis::AnalysisResult first =
        core::analysis::analyze(snapshotOf(firstTrains, ctx));
    QCOMPARE(first.train.index, -1);

    const QVector<QStringList> secondTrains = {g2};
    const core::analysis::AnalysisResult second =
        core::analysis::analyze(snapshotOf(secondTrains, ctx));
    QCOMPARE(second.train.index, 0);
    const AnalysisEvent *trainEvent = findEvent(second.events, AnalysisEvent::Kind::TrainSelected);
    QVERIFY(trainEvent);
    QCOMPARE(trainEvent->trainCode, QStringLiteral("G2"));
}

// initDc.html 在 purpose_codes=0X00 时把 ticket_type_codes 限定为学生票 "3"：
// 学生票模式只提交学生身份乘车人，非学生身份整条跳过并给出事件提示。
void AnalysisTest::generateSubmitTicketAllowsOnlyStudentPassengerType()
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
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 2, ctx.seatTypes);
    QCOMPARE(int(selection.picks.size()), 1);

    const core::analysis::SubmitBuild submitBuild = core::analysis::SubmitFormatter::build(
        snapshot, core::analysis::buildTicketMatrix(snapshot.trains), 0, selection.picks);
    const core::analysis::SubmitInfo &submit = submitBuild.info;

    QCOMPARE(int(submit.seatTypes.size()), 1);
    QCOMPARE(submit.seatTypes[0].first, QStringLiteral("张三"));
    QCOMPARE(submit.seatTypes[0].second, QChar('O'));

    // 每名旅客 9 个字段（以 %2C 代替逗号分隔），第 3 个字段是票种；
    // 成人李四不得混入学生票提交串。
    const QStringList fields = submitFields(submit.submitTicketInfo);
    QCOMPARE(int(fields.size()), 9);
    QCOMPARE(fields[0], QStringLiteral("O"));
    QCOMPARE(fields[1], QStringLiteral("0"));
    QCOMPARE(fields[2], QStringLiteral("3"));
    QCOMPARE(fields[3],
             QString::fromLatin1(QStringLiteral("张三").toUtf8().toPercentEncoding()));
    QCOMPARE(fields[4], QStringLiteral("1"));
    QCOMPARE(fields[5], QStringLiteral("110101199001011234"));
    QCOMPARE(fields[6], QStringLiteral("13800000000"));
    QCOMPARE(fields[7], QStringLiteral("N"));
    QCOMPARE(fields[8], QStringLiteral("enc-zhang"));
    QVERIFY(!submit.submitTicketInfo.contains(QStringLiteral("enc-li")));

    // 老版本乘客串每名旅客 4 个字段：姓名、证件类型、证件号、票种。
    const QStringList oldPassenger = submitFields(submit.oldPassengerTicketInfo);
    QCOMPARE(int(oldPassenger.size()), 4);
    QCOMPARE(oldPassenger[3], QStringLiteral("3"));

    const AnalysisEvent *event = findEvent(
        submitBuild.events, AnalysisEvent::Kind::PassengerTypeNotAllowed);
    QVERIFY(event);
    QVERIFY(event->detail.startsWith(QStringLiteral("李四")));
}

// 提交串按 Passenger::operator== 反查完整资料，不按展示串/姓名猜人：
// 账户里同时有"张三(成人)"和"张三(学生)"时，只提交被选中的学生那条。
void AnalysisTest::submitFormatterMatchesPassengerByIdentityNotDisplayName()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("2"));

    core::Passenger adult = makePassenger(
        QStringLiteral("张三"), QStringLiteral("1"),
        QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
        QStringLiteral("enc-adult"));
    adult.passTypeName = QStringLiteral("成人");
    core::Passenger student = makePassenger(
        QStringLiteral("张三"), QStringLiteral("3"),
        QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
        QStringLiteral("enc-student"));
    student.passTypeName = QStringLiteral("学生");

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.allPassengers = QVector<core::Passenger>{adult, student};
    // 只选学生；展示串与成人不同名，但算法根本不读它。
    ctx.passengerItems = QList<core::Passenger>{student};
    ctx.passengers = QStringList{student.displayName()};
    configureSeatPrio(ctx, false, true, false, false, false);
    ctx.grabSetting.isStudent = true;

    const core::analysis::SelectionSnapshot snapshot = snapshotOf({train}, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 1, ctx.seatTypes);
    QCOMPARE(int(selection.picks.size()), 1);

    const core::analysis::SubmitBuild build = core::analysis::SubmitFormatter::build(
        snapshot, core::analysis::buildTicketMatrix(snapshot.trains), 0, selection.picks);
    const QStringList fields = submitFields(build.info.submitTicketInfo);
    QCOMPARE(int(fields.size()), 9);
    QCOMPARE(fields[2], QStringLiteral("3"));
    QCOMPARE(fields[8], QStringLiteral("enc-student"));
    QVERIFY(!build.info.submitTicketInfo.contains(QStringLiteral("enc-adult")));
    QVERIFY(build.events.isEmpty());

    const QStringList oldPassenger = submitFields(build.info.oldPassengerTicketInfo);
    QCOMPARE(int(oldPassenger.size()), 4);
    QCOMPARE(oldPassenger[3], QStringLiteral("3"));
}

// 非学生模式下 "3" 必须写成 "1"，否则 12306 拒单。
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
    const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
    const core::analysis::SeatSelection selection =
        pickSeats(snapshot, 0, 2, ctx.seatTypes);

    const core::analysis::SubmitInfo submit =
        buildSubmit(snapshot, 0, selection.picks);

    const QStringList fields = submitFields(submit.submitTicketInfo);
    QCOMPARE(int(fields.size()), 18);
    QCOMPARE(fields[2], QStringLiteral("1"));
    QCOMPARE(fields[11], QStringLiteral("1"));

    // passengerTicketStr 降级为成人，但 oldPassengerStr 保留名册原始 passenger_type，
    // 与官网 getOldPassengers() 一致（学生身份仍为 "3"）。
    const QStringList oldPassenger = submitFields(submit.oldPassengerTicketInfo);
    QCOMPARE(int(oldPassenger.size()), 8);
    QCOMPARE(oldPassenger[3], QStringLiteral("3"));
    QCOMPARE(oldPassenger[7], QStringLiteral("1"));
}

// 官网 IsStudentDate：学生票仅在暑假 6/1–9/30、寒假 12/1–3/31 办理；
// 非窗口期即使勾选了学生票也按成人票办理，且 oldPassengerStr 保留原始身份。
void AnalysisTest::submitTicketRespectsStudentDateWindowAndKeepsRawOldPassengerType()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("2"));

    core::Passenger student = makePassenger(QStringLiteral("张三"), QStringLiteral("3"),
                                            QStringLiteral("110101199001011234"),
                                            QStringLiteral("13800000000"),
                                            QStringLiteral("enc-student"));
    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{student.displayName()};
    ctx.passengerItems = QList<core::Passenger>{student};
    ctx.allPassengers = QVector<core::Passenger>{student};
    configureSeatPrio(ctx, false, true, false, false, false);
    ctx.grabSetting.isStudent = true;
    ctx.tourDate = QStringLiteral("2026-05-01"); // 非学生票窗口

    const core::analysis::SelectionSnapshot snapshot = snapshotOf({train}, ctx);
    const core::analysis::SeatSelection selection = pickSeats(snapshot, 0, 1, ctx.seatTypes);
    const core::analysis::SubmitBuild build = core::analysis::SubmitFormatter::build(
        snapshot, core::analysis::buildTicketMatrix(snapshot.trains), 0, selection.picks);

    const QStringList fields = submitFields(build.info.submitTicketInfo);
    QCOMPARE(fields[2], QStringLiteral("1"));
    const QStringList oldPassenger = submitFields(build.info.oldPassengerTicketInfo);
    QCOMPARE(oldPassenger[3], QStringLiteral("3"));

    // 窗口内则提交票种与学生票查询 purpose_codes 都生效。
    ctx.tourDate = QStringLiteral("2026-12-30");
    const core::analysis::SelectionSnapshot winter = snapshotOf({train}, ctx);
    const core::analysis::SeatSelection winterSeats = pickSeats(winter, 0, 1, ctx.seatTypes);
    const core::analysis::SubmitBuild winterBuild = core::analysis::SubmitFormatter::build(
        winter, core::analysis::buildTicketMatrix(winter.trains), 0, winterSeats.picks);
    QCOMPARE(submitFields(winterBuild.info.submitTicketInfo)[2], QStringLiteral("3"));
    QCOMPARE(submitFields(winterBuild.info.oldPassengerTicketInfo)[3], QStringLiteral("3"));
}

void AnalysisTest::studentTicketDateWindowAndPurposeCodes()
{
    QVERIFY(core::isStudentTicketDate(QDate(2026, 6, 1)));
    QVERIFY(core::isStudentTicketDate(QDate(2026, 9, 30)));
    QVERIFY(!core::isStudentTicketDate(QDate(2026, 10, 1)));
    QVERIFY(core::isStudentTicketDate(QDate(2026, 12, 1)));
    QVERIFY(core::isStudentTicketDate(QDate(2026, 12, 31)));
    QVERIFY(core::isStudentTicketDate(QDate(2027, 3, 31)));
    QVERIFY(!core::isStudentTicketDate(QDate(2027, 4, 1)));
    QVERIFY(!core::isStudentTicketDate(QDate()));

    QVERIFY(core::studentTicketEnabled(true, QStringLiteral("2026-12-30")));
    QVERIFY(!core::studentTicketEnabled(true, QStringLiteral("2026-05-01")));
    QVERIFY(!core::studentTicketEnabled(false, QStringLiteral("2026-12-30")));
    // 未传日期（纯算法用例）时尊重开关。
    QVERIFY(core::studentTicketEnabled(true, QString()));

    QCOMPARE(core::queryPurposeCodes(true), QStringLiteral("0X00"));
    QCOMPARE(core::queryPurposeCodes(false), QStringLiteral("ADULT"));
}

// 学生票对普通旅客列车：硬座/硬卧可买，软卧不可买；
// 选车、提交串与候补席别都不得混入不支持席别。
void AnalysisTest::studentTicketSeatRestrictionFiltersUnsupportedSeats()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, ESWZNUM, QStringLiteral("5"));
    setSeat(train, EZYNUM, QStringLiteral("3"));
    setSeat(train, EZENUM, QStringLiteral("2"));

    core::Passenger student = makePassenger(QStringLiteral("张三"), QStringLiteral("3"),
                                            QStringLiteral("110101199001011234"),
                                            QStringLiteral("13800000000"),
                                            QStringLiteral("enc-student"));
    core::SelectionContext ctx;
    // 价格高优先：若不过滤会先选最贵的商务座 9。
    configureSeatPrio(ctx, false, false, false, true, false);
    configureTrainPrio(ctx, false, false, false, false);
    ctx.grabSetting.isStudent = true;
    ctx.tourDate = QStringLiteral("2026-12-30");
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1")});
    ctx.seatTypes = QStringList{QStringLiteral("商务座"), QStringLiteral("一等座"),
                                QStringLiteral("二等座")};
    ctx.passengers = QStringList{student.displayName()};
    ctx.passengerItems = QList<core::Passenger>{student};
    ctx.allPassengers = QVector<core::Passenger>{student};

    const core::analysis::SelectionSnapshot winter = snapshotOf({train}, ctx);
    const core::analysis::AnalysisResult studentResult = core::analysis::analyze(winter);
    QVERIFY(studentResult.ok());
    QCOMPARE(int(studentResult.submit.seatTypes.size()), 1);
    QCOMPARE(studentResult.submit.seatTypes[0].second,
             core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("一等座")));
    QCOMPARE(submitFields(studentResult.submit.submitTicketInfo)[0], QStringLiteral("M"));
    QCOMPARE(submitFields(studentResult.submit.submitTicketInfo)[2], QStringLiteral("3"));

    // 非学生票模式不受此限制，价格高优先仍可选商务座。
    ctx.grabSetting.isStudent = false;
    const core::analysis::SelectionSnapshot adult = snapshotOf({train}, ctx);
    const core::analysis::AnalysisResult adultResult = core::analysis::analyze(adult);
    QVERIFY(adultResult.ok());
    QCOMPARE(adultResult.submit.seatTypes[0].second,
             core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("商务座")));

    // 直接构造的 picks 也要兜底：学生票模式跳过商务座并给出事实事件。
    SeatPick businessPick;
    businessPick.column = core::SeatTypeCatalog::ticketIndex(ESWZNUM);
    businessPick.name = QStringLiteral("商务座");
    businessPick.taken = 1;
    const core::analysis::SubmitBuild blocked = core::analysis::SubmitFormatter::build(
        winter, core::analysis::buildTicketMatrix(winter.trains), 0, {businessPick});
    QVERIFY(blocked.info.submitTicketInfo.isEmpty());
    QCOMPARE(countEvents(blocked.events, AnalysisEvent::Kind::SeatTypeNotAllowed), 1);

    // 候补席别同样只发现 M/O。
    QStringList candidateTrain = train;
    markCandidateTrain(candidateTrain);
    setSeat(candidateTrain, ESWZNUM, QStringLiteral("0"));
    setSeat(candidateTrain, EZYNUM, QStringLiteral("0"));
    setSeat(candidateTrain, EZENUM, QStringLiteral("0"));
    ctx.grabSetting.isStudent = true;
    const core::analysis::SelectionSnapshot candidateSnapshot = snapshotOf({candidateTrain}, ctx);
    const core::analysis::CandidateResult candidate = core::analysis::analyzeCandidate(
        candidateSnapshot, QStringLiteral("2026-12-30"), ctx.seatTypes,
        labelSet(QStringList{QStringLiteral("G1")}));
    QVERIFY(candidate.hasCandidate);
    QVERIFY(candidate.discoveredSeatTypes.contains(QChar('M')));
    QVERIFY(candidate.discoveredSeatTypes.contains(QChar('O')));
    QVERIFY(!candidate.discoveredSeatTypes.contains(QChar('9')));
}

// 学生票对普通旅客列车：硬座、硬卧可买（硬卧仅卧铺部分全价），软卧不适用。
// 席别过滤后按勾选顺序取票，提交码用席别表派生的 '3'(硬卧)/'1'(硬座)。
void AnalysisTest::studentTicketAllowsHardSeatAndHardSleeper()
{
    QStringList train = makeTrain(QStringLiteral("K101"));
    setSeat(train, ERWNUM, QStringLiteral("5"));   // 软卧
    setSeat(train, EYWNUM, QStringLiteral("4"));   // 硬卧
    setSeat(train, EYZNUM, QStringLiteral("10"));  // 硬座

    core::Passenger student = makePassenger(QStringLiteral("张三"), QStringLiteral("3"),
                                            QStringLiteral("110101199001011234"),
                                            QStringLiteral("13800000000"),
                                            QStringLiteral("enc-student"));
    core::SelectionContext ctx;
    // 严格按勾选顺序：软卧排在硬卧前，若不过滤会先选软卧。
    configureSeatPrio(ctx, false, true, false, false, false);
    configureTrainPrio(ctx, false, false, false, false);
    ctx.grabSetting.isStudent = true;
    ctx.tourDate = QStringLiteral("2026-12-30");
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("K101")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("K101")});
    ctx.seatTypes = QStringList{QStringLiteral("软卧"), QStringLiteral("硬卧"),
                                QStringLiteral("硬座")};
    ctx.passengers = QStringList{student.displayName()};
    ctx.passengerItems = QList<core::Passenger>{student};
    ctx.allPassengers = QVector<core::Passenger>{student};

    // 软卧不适用被过滤，按勾选顺序取硬卧。
    const core::analysis::SelectionSnapshot hardSleeperSnapshot = snapshotOf({train}, ctx);
    const core::analysis::AnalysisResult hardSleeperResult =
        core::analysis::analyze(hardSleeperSnapshot);
    QVERIFY(hardSleeperResult.ok());
    QCOMPARE(int(hardSleeperResult.submit.seatTypes.size()), 1);
    QCOMPARE(hardSleeperResult.submit.seatTypes[0].second,
             core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("硬卧")));
    QCOMPARE(submitFields(hardSleeperResult.submit.submitTicketInfo)[0], QStringLiteral("3"));
    QCOMPARE(submitFields(hardSleeperResult.submit.submitTicketInfo)[2], QStringLiteral("3"));

    // 硬卧售罄时落到硬座，提交码 '1'，票种仍是学生票 '3'。
    QStringList hardSeatTrain = train;
    setSeat(hardSeatTrain, EYWNUM, QStringLiteral("0"));
    const core::analysis::SelectionSnapshot hardSeatSnapshot = snapshotOf({hardSeatTrain}, ctx);
    const core::analysis::AnalysisResult hardSeatResult =
        core::analysis::analyze(hardSeatSnapshot);
    QVERIFY(hardSeatResult.ok());
    QCOMPARE(int(hardSeatResult.submit.seatTypes.size()), 1);
    QCOMPARE(hardSeatResult.submit.seatTypes[0].second,
             core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("硬座")));
    QCOMPARE(submitFields(hardSeatResult.submit.submitTicketInfo)[0], QStringLiteral("1"));
    QCOMPARE(submitFields(hardSeatResult.submit.submitTicketInfo)[2], QStringLiteral("3"));

    // 只勾选软卧：学生票不适用，不得退而求其次提交软卧。
    ctx.seatTypes = QStringList{QStringLiteral("软卧")};
    const core::analysis::SelectionSnapshot onlySoftSleeper = snapshotOf({train}, ctx);
    const core::analysis::AnalysisResult softSleeperResult =
        core::analysis::analyze(onlySoftSleeper);
    QVERIFY(!softSleeperResult.ok());
    QVERIFY(softSleeperResult.submit.submitTicketInfo.isEmpty());
}

// initDc 的 maxTicketNum / init_limit_ticket_num = 19：
// 超过上限整轮判失败，不静默截断乘车人。
void AnalysisTest::passengerLimitPerOrderIsEnforced()
{
    QCOMPARE(core::kMaxPassengersPerOrder, 19);

    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("有"));

    core::SelectionContext ctx;
    configureSeatPrio(ctx, false, true, false, false, false);
    ctx.grabSetting.isStudent = true;
    ctx.tourDate = QStringLiteral("2026-12-30");
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1")});
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    QList<core::Passenger> students;
    for (int i = 0; i < core::kMaxPassengersPerOrder + 1; ++i) {
        students.append(makePassenger(
            QStringLiteral("学生%1").arg(i), QStringLiteral("3"),
            QStringLiteral("11010119900101%1").arg(i, 4, 10, QChar('0')),
            QStringLiteral("13800000000"), QStringLiteral("enc-%1").arg(i)));
    }
    ctx.passengerItems = students;
    ctx.allPassengers = students.toVector();
    const core::analysis::SelectionSnapshot snapshot = snapshotOf({train}, ctx);

    const core::analysis::AnalysisResult over = core::analysis::analyze(snapshot);
    QCOMPARE(over.failure, core::analysis::FailureReason::TooManyPassengers);
    QVERIFY(over.submit.submitTicketInfo.isEmpty());
    const AnalysisEvent *limit =
        findEvent(over.events, AnalysisEvent::Kind::PassengerLimitExceeded);
    QVERIFY(limit != nullptr);
    QCOMPARE(limit->detail, QString::number(core::kMaxPassengersPerOrder + 1));

    core::analysis::SelectionSnapshot within = snapshot;
    within.context.passengerItems = students.mid(0, core::kMaxPassengersPerOrder);
    const core::analysis::AnalysisResult ok = core::analysis::analyze(within);
    QVERIFY(ok.ok());
    QCOMPARE(ok.submit.submitTicketInfo.split(QLatin1Char('_'), Qt::SkipEmptyParts).size(),
             core::kMaxPassengersPerOrder);
}

// 无座的提交码要换成二等座（O）或硬座（1），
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
        const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
        const core::analysis::SeatSelection selection =
            pickSeats(snapshot, 0, 1, ctx.seatTypes);
        QCOMPARE(int(selection.picks.size()), 1);
        QCOMPARE(selection.picks[0].column, seatColumn(EWZNUM));

        const core::analysis::SubmitInfo submit =
            buildSubmit(snapshot, 0, selection.picks);
        QCOMPARE(int(submit.seatTypes.size()), 1);
        QCOMPARE(submit.seatTypes[0].second, QChar('O'));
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
        const core::analysis::SelectionSnapshot snapshot = snapshotOf(trains, ctx);
        const core::analysis::SeatSelection selection =
            pickSeats(snapshot, 0, 1, ctx.seatTypes);
        QCOMPARE(int(selection.picks.size()), 1);

        const core::analysis::SubmitInfo submit =
            buildSubmit(snapshot, 0, selection.picks);
        QCOMPARE(int(submit.seatTypes.size()), 1);
        QCOMPARE(submit.seatTypes[0].second, QChar('1'));
    }
}

// 余票里的“有/无/无数据”是协议值，不是三条可以各自硬编码的魔法数字：
// 它们必须能从同一个值对象读出来，语义判定也只由它给出。
void AnalysisTest::ticketCountSentinelsDescribeValueObject()
{
    QCOMPARE(core::TicketCount::kPlenty, 10000);
    QCOMPARE(core::TicketCount::kSoldOut, 0);
    QCOMPARE(core::TicketCount::kUnknown, -1);

    const core::TicketCount plenty(core::TicketCount::kPlenty);
    const core::TicketCount soldOut(core::TicketCount::kSoldOut);
    const core::TicketCount unknown; // 默认就是“无数据”

    QVERIFY(plenty.isPlenty());
    QVERIFY(!plenty.isSoldOut());
    QVERIFY(!plenty.isUnknown());
    QVERIFY(plenty.hasTickets());
    QVERIFY(soldOut.isSoldOut());
    QVERIFY(!soldOut.hasTickets());
    QVERIFY(unknown.isUnknown());
    QVERIFY(!unknown.hasTickets());
    QVERIFY(plenty != soldOut);
    QVERIFY(unknown == core::TicketCount(core::TicketCount::kUnknown));
}

// 票种码与席别提交码是协议值：转换/分组/可选集合只由 core 定义，
// 提交、候补、选铺与界面都从这些入口取，不再各自写 "3"/"1"/QChar('W')。
void AnalysisTest::protocolTypeCodesAreDefinedInCore()
{
    const QString adult = core::passengerTypeCode(core::PassengerType::Adult);
    const QString student = core::passengerTypeCode(core::PassengerType::Student);
    const QString child = core::passengerTypeCode(core::PassengerType::Child);

    // 非学生模式把学生票降级为成人票，其他票种原样上报。
    QCOMPARE(core::effectivePassengerTypeCode(student, false), adult);
    QCOMPARE(core::effectivePassengerTypeCode(child, false), child);
    QCOMPARE(core::effectivePassengerTypeCode(adult, false), adult);

    // 学生票查询（0X00）下 initDc 的 ticket_type_codes 只有学生票：
    // 只有学生身份能上报 "3"，成人/儿童/残军一律不可提交（空串）。
    QVERIFY(core::isStudentPassengerType(student));
    QVERIFY(!core::isStudentPassengerType(adult));
    QCOMPARE(core::effectivePassengerTypeCode(student, true), student);
    QVERIFY(core::effectivePassengerTypeCode(adult, true).isEmpty());
    QVERIFY(core::effectivePassengerTypeCode(child, true).isEmpty());
    QVERIFY(core::effectivePassengerTypeCode(
                core::passengerTypeCode(core::PassengerType::Disabled), true).isEmpty());

    // 席别码从席别表派生：卧铺包含表里没有独立行的 一等卧/二等卧。
    const QChar hardSleeper = core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("硬卧"));
    const QChar second = core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("二等座"));
    QVERIFY(core::SeatTypeCatalog::isBerthSubmitCode(hardSleeper));
    QVERIFY(core::SeatTypeCatalog::isBerthSubmitCode(QChar('I')));
    QVERIFY(core::SeatTypeCatalog::isBerthSubmitCode(QChar('J')));
    QVERIFY(!core::SeatTypeCatalog::isBerthSubmitCode(second));
    QVERIFY(!core::SeatTypeCatalog::isBerthSubmitCode(
        core::SeatTypeCatalog::unsupportedCode()));

    // 在线选座只覆盖 5 种座席，列表来自席别表而不是界面手抄。
    const QVector<QChar> reservable = core::SeatTypeCatalog::reservableSubmitCodes();
    QCOMPARE(reservable.size(), 5);
    for (const QString &name : {QStringLiteral("一等座"), QStringLiteral("二等座"),
                                QStringLiteral("特等座"), QStringLiteral("商务座"),
                                QStringLiteral("优选一等座")}) {
        QVERIFY(reservable.contains(core::SeatTypeCatalog::submitCodeOfName(name)));
    }
    QVERIFY(!reservable.contains(core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("无座"))));

    // 学生票席别：普速硬座/硬卧/无座 + 动车组一等座/二等座/动卧。
    // 名单按 selectRank 排序，不含商务座、特等座、优选一等座、软座、软卧、高级软卧。
    const QStringList studentSeats =
        core::SeatTypeCatalog::studentTicketSelectableSeatNames();
    const QStringList expectedStudentSeats = QStringList{
        QStringLiteral("一等座"), QStringLiteral("二等座"), QStringLiteral("动卧"),
        QStringLiteral("硬卧"), QStringLiteral("硬座"), QStringLiteral("无座")};
    QCOMPARE(studentSeats, expectedStudentSeats);
    for (const QString &name : {QStringLiteral("一等座"), QStringLiteral("二等座"),
                                QStringLiteral("动卧"), QStringLiteral("硬卧"),
                                QStringLiteral("硬座"), QStringLiteral("无座")}) {
        QVERIFY2(core::SeatTypeCatalog::isStudentTicketSeatName(name), qPrintable(name));
    }
    for (const QString &name : {QStringLiteral("商务座"), QStringLiteral("特等座"),
                                QStringLiteral("优选一等座"), QStringLiteral("软座"),
                                QStringLiteral("软卧"), QStringLiteral("高级软卧"),
                                QStringLiteral("其他")}) {
        QVERIFY2(!core::SeatTypeCatalog::isStudentTicketSeatName(name), qPrintable(name));
    }
    QVERIFY(core::SeatTypeCatalog::isStudentTicketSubmitCode(second));
    QVERIFY(core::SeatTypeCatalog::isStudentTicketSubmitCode(hardSleeper));
    QVERIFY(core::SeatTypeCatalog::isStudentTicketSubmitCode(
        core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("硬座"))));
    QVERIFY(!core::SeatTypeCatalog::isStudentTicketSubmitCode(
        core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("商务座"))));
    QVERIFY(!core::SeatTypeCatalog::isStudentTicketSubmitCode(
        core::SeatTypeCatalog::submitCodeOfName(QStringLiteral("软卧"))));
    QCOMPARE(core::kMaxPassengersPerOrder, 19);
}

void AnalysisTest::countTicketsSumsColumnsForRanking()
{
    QStringList twoPlenty = makeTrain(QStringLiteral("G1"));
    setSeat(twoPlenty, EZENUM, QStringLiteral("有"));
    setSeat(twoPlenty, EZYNUM, QStringLiteral("有"));

    QStringList plentyAndOne = makeTrain(QStringLiteral("G2"));
    setSeat(plentyAndOne, EZENUM, QStringLiteral("有"));
    setSeat(plentyAndOne, EZYNUM, QStringLiteral("1"));

    const core::analysis::SelectionSnapshot snapshot =
        snapshotOf(QVector<QStringList>{twoPlenty, plentyAndOne}, core::SelectionContext());
    const core::analysis::TicketMatrix matrix =
        core::analysis::buildTicketMatrix(snapshot.trains);
    const QVector<int> columns = core::SeatTypeCatalog::ticketIndexesOfNames(
        QList<QString>{QStringLiteral("二等座"), QStringLiteral("一等座")});

    // 总量要真实相加：两列“有”比一列“有”加一张更优先，选车时能区分开。
    const int twoPlentyTotal = core::analysis::countTickets(matrix, 0, columns);
    const int plentyAndOneTotal = core::analysis::countTickets(matrix, 1, columns);
    QCOMPARE(twoPlentyTotal, 2 * core::TicketCount::kPlenty);
    QCOMPARE(plentyAndOneTotal, core::TicketCount::kPlenty + 1);
    QVERIFY(twoPlentyTotal > plentyAndOneTotal);
}

// “无”(0) 与 “*”(-1) 在候补判定里含义不同：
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

    const QVector<QStringList> trains = {soldOut, unavailable};
    const QString date = QStringLiteral("2026-12-01");
    const core::analysis::CandidateResult result = core::analysis::analyzeCandidate(
        snapshotOf(trains, ctx), date, ctx.seatTypes, ctx.selectedTrainSet);
    QVERIFY(result.hasCandidate);

    // 只有“无”产生了席别码，因此只有 G1 进入候选结构；G2 的“*”被跳过。
    const CandidateDateInfo &info = result.candidateInfo;
    QCOMPARE(int(info.train.size()), 1);
    QCOMPARE(info.date, date);
    QVERIFY(info.hasUpdate);
    QCOMPARE(info.train[0].trainCode, QStringLiteral("G1"));
    QCOMPARE(int(info.train[0].seatType.size()), 1);
    QCOMPARE(info.train[0].seatType[0], QChar('O'));
    QCOMPARE(int(result.discoveredSeatTypes.size()), 1);
    QCOMPARE(result.discoveredSeatTypes[0], QChar('O'));
    QVERIFY(result.events.isEmpty());
}

// 候补席别收集：跳过“其他”“无座”，其余 0 张票即候选。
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

    const core::analysis::CandidateResult result = core::analysis::analyzeCandidate(
        snapshotOf(trains, ctx), QStringLiteral("2026-12-01"), ctx.seatTypes,
        ctx.selectedTrainSet);
    QVERIFY(result.hasCandidate);
    const CandidateDateInfo &info = result.candidateInfo;
    QCOMPARE(int(info.train.size()), 1);
    QCOMPARE(info.train[0].trainCode, QStringLiteral("G1"));
    QCOMPARE(info.train[0].secretStr, QStringLiteral("secret-G1"));
    QCOMPARE(int(info.train[0].seatType.size()), 1);
    QCOMPARE(info.train[0].seatType[0], QChar('O'));
    QCOMPARE(int(result.discoveredSeatTypes.size()), 1);
    QCOMPARE(result.discoveredSeatTypes[0], QChar('O'));
    QVERIFY(result.events.isEmpty());

    // forceCandidate：只要该席别存在（!= -1）就纳入候选，哪怕还有票。
    core::SelectionContext forced = ctx;
    forced.candidateSetting.forceCandidate = true;
    const core::analysis::CandidateResult forcedResult = core::analysis::analyzeCandidate(
        snapshotOf(trains, forced), QStringLiteral("2026-12-01"), forced.seatTypes,
        forced.selectedTrainSet);
    QVERIFY(forcedResult.hasCandidate);
    QCOMPARE(int(forcedResult.candidateInfo.train.size()), 1);
    QCOMPARE(int(forcedResult.candidateInfo.train[0].seatType.size()), 2);
    QCOMPARE(forcedResult.candidateInfo.train[0].seatType[0], QChar('O'));
    QCOMPARE(forcedResult.candidateInfo.train[0].seatType[1], QChar('M'));
    QCOMPARE(int(forcedResult.discoveredSeatTypes.size()), 2);
}

// M7：快照里没有回调，发现的席别只从结果返回。同一份输入重放两次，
// 结果逐位一致；调用方之外的状态（这里用一份"外部账本"模拟）不会被分析改动。
void AnalysisTest::candidateAnalysisIsReplayableWithoutCallbacks()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    markCandidateTrain(g1);
    setSeat(g1, EZENUM, QStringLiteral("0"));
    setSeat(g1, EZYNUM, QStringLiteral("0"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    const core::analysis::SelectionSnapshot snapshot = snapshotOf({g1}, ctx);

    QVector<QChar> outsideLedger;
    const core::analysis::CandidateResult first = core::analysis::analyzeCandidate(
        snapshot, QStringLiteral("2026-12-01"), ctx.seatTypes, ctx.selectedTrainSet);
    QVERIFY(outsideLedger.isEmpty());
    const core::analysis::CandidateResult second = core::analysis::analyzeCandidate(
        snapshot, QStringLiteral("2026-12-01"), ctx.seatTypes, ctx.selectedTrainSet);

    QCOMPARE(int(first.discoveredSeatTypes.size()), 2);
    QCOMPARE(int(second.discoveredSeatTypes.size()), first.discoveredSeatTypes.size());
    for (int i = 0; i < first.discoveredSeatTypes.size(); ++i) {
        QCOMPARE(second.discoveredSeatTypes[i], first.discoveredSeatTypes[i]);
    }
    QCOMPARE(second.hasCandidate, first.hasCandidate);
    QCOMPARE(int(second.candidateInfo.train.size()), first.candidateInfo.train.size());
    QVERIFY(outsideLedger.isEmpty());
}

// M8：一次查询的所有分析作为一条命令执行，先后与短路规则只有一份实现。
void AnalysisTest::batchTicketFirstSkipsCandidateWhenTrainSelected()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("5"));
    QStringList candidate = makeTrain(QStringLiteral("G2"));
    markCandidateTrain(candidate);
    setSeat(candidate, EZENUM, QStringLiteral("0"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    ctx.selectedTrainList = labelList(QStringList{QStringLiteral("G1")});
    configureTrainPrio(ctx, false, true, false, false);
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    core::analysis::AnalysisRequest request;
    request.generation = 42;
    request.wantTicket = true;
    request.wantCandidate = true;
    request.ticketSnapshot = snapshotOf({g1}, ctx);
    request.candidateSnapshot = snapshotOf({candidate}, ctx);
    request.seatTypes = ctx.seatTypes;
    request.trains = labelSet(QStringList{QStringLiteral("G2")});
    request.date = QStringLiteral("2026-12-01");

    const core::analysis::AnalysisOutcome outcome = core::analysis::analyzeBatch(request);
    QCOMPARE(outcome.generation, quint64(42));
    QVERIFY(outcome.ticketAttempted);
    QVERIFY(outcome.ticket.hasSelectedTrain());
    QVERIFY(!outcome.candidateAttempted);   // 选到车就不必再算候补
}

void AnalysisTest::batchCandidateFirstSkipsTicketWhenCandidateFound()
{
    QStringList g1 = makeTrain(QStringLiteral("G1"));
    setSeat(g1, EZENUM, QStringLiteral("5"));
    QStringList candidate = makeTrain(QStringLiteral("G2"));
    markCandidateTrain(candidate);
    setSeat(candidate, EZENUM, QStringLiteral("0"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    ctx.grabSetting.ticketSetting.partialSubmit = false;

    core::analysis::AnalysisRequest request;
    request.wantTicket = true;
    request.wantCandidate = true;
    request.candidateFirst = true;
    request.ticketSnapshot = snapshotOf({g1}, ctx);
    request.candidateSnapshot = snapshotOf({candidate}, ctx);
    request.seatTypes = ctx.seatTypes;
    request.trains = labelSet(QStringList{QStringLiteral("G2")});
    request.date = QStringLiteral("2026-12-01");

    const core::analysis::AnalysisOutcome outcome = core::analysis::analyzeBatch(request);
    QVERIFY(outcome.candidateAttempted);
    QVERIFY(outcome.candidate.hasCandidate);
    QVERIFY(!outcome.ticketAttempted);   // 候补命中就不必再算选车
    QCOMPARE(int(outcome.candidate.discoveredSeatTypes.size()), 1);
}

void AnalysisTest::batchRunsCandidateWhenTicketFindsNothing()
{
    // 默认席别全是 "*"：选车必然失败，应回落到候补分析。
    QStringList empty = makeTrain(QStringLiteral("G1"));
    QStringList candidate = makeTrain(QStringLiteral("G2"));
    markCandidateTrain(candidate);
    setSeat(candidate, EZENUM, QStringLiteral("0"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.passengers = QStringList{QStringLiteral("a")};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    configureTrainPrio(ctx, false, true, false, false);

    core::analysis::AnalysisRequest request;
    request.wantTicket = true;
    request.wantCandidate = true;
    request.ticketSnapshot = snapshotOf({empty}, ctx);
    request.candidateSnapshot = snapshotOf({candidate}, ctx);
    request.seatTypes = ctx.seatTypes;
    request.trains = labelSet(QStringList{QStringLiteral("G2")});
    request.date = QStringLiteral("2026-12-01");

    const core::analysis::AnalysisOutcome first = core::analysis::analyzeBatch(request);
    const core::analysis::AnalysisOutcome second = core::analysis::analyzeBatch(request);
    QVERIFY(first.ticketAttempted);
    QVERIFY(!first.ticket.hasSelectedTrain());
    QVERIFY(first.candidateAttempted);
    QVERIFY(first.candidate.hasCandidate);
    QCOMPARE(second.candidateAttempted, first.candidateAttempted);
    QCOMPARE(int(second.candidate.discoveredSeatTypes.size()),
             first.candidate.discoveredSeatTypes.size());
}

// M8：回包里的车次行只筛一次，界面直接消费筛好的结果。
void AnalysisTest::selectTicketRowsSeparatesBookableAndCandidate()
{
    QStringList bookable = makeTrain(QStringLiteral("G1"));
    QStringList noSecret = makeTrain(QStringLiteral("G2"));
    noSecret[ESECRETSTR].clear();
    QStringList candidateOnly = makeTrain(QStringLiteral("G3"));
    candidateOnly[ECANWEBBUY] = QStringLiteral("N");

    core::TicketQueryResult result;
    result.trains = {bookable, noSecret, candidateOnly};

    const core::analysis::TicketRows withCandidate =
        core::analysis::selectTicketRows(result, true);
    QCOMPARE(withCandidate.canBooking, 1);
    QCOMPARE(int(withCandidate.available.size()), 1);
    QCOMPARE(withCandidate.available[0][ESTATIONTRAINCODE], QStringLiteral("G1"));
    // 候选包含所有可提交的行：能预订的 G1 与不可预订的 G3；G2 没有 secretStr。
    QCOMPARE(int(withCandidate.candidate.size()), 2);
    QVERIFY(!withCandidate.candidate[0][ESECRETSTR].isEmpty());
    QVERIFY(!withCandidate.candidate[1][ESECRETSTR].isEmpty());

    const core::analysis::TicketRows noCandidate =
        core::analysis::selectTicketRows(result, false);
    QVERIFY(noCandidate.candidate.isEmpty());
    QCOMPARE(noCandidate.canBooking, 1);
}

void AnalysisTest::selectTicketRowsSkipsRowsMissingSecretKey()
{
    // 正常回包已经被 parse() 按 ETRAININFOMAX 过滤；这里只验证筛选函数自身
    // 遇到残行不会越界，也不会把没有 secretStr 的行当成可提交车次。
    QStringList shortRow;
    shortRow << QStringLiteral("secret-short");  // 只有 secretStr，没有 ECANWEBBUY 列
    core::TicketQueryResult result;
    result.trains = {QStringList{}, shortRow};
    const core::analysis::TicketRows rows = core::analysis::selectTicketRows(result, true);
    QCOMPARE(rows.canBooking, 0);
    QVERIFY(rows.available.isEmpty());  // 字段不足，不能算可预订
    QCOMPARE(int(rows.candidate.size()), 1);
    QCOMPARE(rows.candidate[0][ESECRETSTR], QStringLiteral("secret-short"));
}

// ECANDIDATESEATLIMIT 命中的席别被跳过并产生一条事实。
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

    // 两个席别都被限流跳过：没有可提交项，返回 false，候选结构为空。
    const core::analysis::CandidateResult result = core::analysis::analyzeCandidate(
        snapshotOf(trains, ctx), QStringLiteral("2026-12-01"), ctx.seatTypes,
        ctx.selectedTrainSet);
    QVERIFY(!result.hasCandidate);
    QCOMPARE(int(result.events.size()), 2);
    QCOMPARE(countEvents(result.events, AnalysisEvent::Kind::CandidateSeatSkipped), 2);
    const AnalysisEvent *skipped =
        findEvent(result.events, AnalysisEvent::Kind::CandidateSeatSkipped);
    QVERIFY(skipped);
    QCOMPARE(skipped->trainCode, QStringLiteral("G1"));
    QCOMPARE(skipped->seatName, QStringLiteral("二等座"));
    QVERIFY(result.candidateInfo.train.isEmpty());
    QVERIFY(result.discoveredSeatTypes.isEmpty());
}

// 没 secret、非候选车、未被勾选的车次都不进入候选结构。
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
    const core::analysis::CandidateResult result = core::analysis::analyzeCandidate(
        snapshotOf(trains, ctx), QStringLiteral("2026-12-01"), ctx.seatTypes,
        ctx.selectedTrainSet);
    QVERIFY(result.hasCandidate);
    QCOMPARE(int(result.candidateInfo.train.size()), 1);
    QCOMPARE(result.candidateInfo.train[0].trainCode, QStringLiteral("G1"));
    QCOMPARE(int(result.candidateInfo.train[0].seatType.size()), 1);
    QVERIFY(result.events.isEmpty());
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

    const core::analysis::SelectionSnapshot snapshot = snapshotOf(noTrains, ctx);
    const core::analysis::AnalysisResult result = core::analysis::analyze(snapshot);
    QCOMPARE(result.train.index, -1);
    QVERIFY(result.submit.submitTicketInfo.isEmpty());
    QVERIFY(result.submit.oldPassengerTicketInfo.isEmpty());
    QVERIFY(result.submit.seatTypes.isEmpty());
    QVERIFY(result.events.isEmpty());

    // 四条车次规则在空输入下都必须安全返回 -1。
    using core::analysis::TrainRule;
    QCOMPARE(pickTrain(snapshot, QString(), TrainRule::SufficientTicket).index,
             -1);
    QCOMPARE(pickTrain(snapshot, QString(), TrainRule::SelectedOrder).index, -1);
    QCOMPARE(pickTrain(snapshot, QString(), TrainRule::ShortestTravel).index, -1);
    QCOMPARE(pickTrain(snapshot, QString(), TrainRule::EarliestDeparture).index,
             -1);

    QVERIFY(pickSeats(snapshot, 0, 1, ctx.seatTypes).picks.isEmpty());
    QVERIFY(!core::analysis::analyzeCandidate(snapshot, QStringLiteral("2026-12-01"),
                                               ctx.seatTypes, ctx.selectedTrainSet)
                 .hasCandidate);

    const core::analysis::AnalysisResult single =
        core::analysis::analyzeSingleTrain(snapshot, QStringLiteral("G1"), ctx.seatTypes, 1);
    QCOMPARE(single.train.index, -1);
    QVERIFY(single.seatPicks.isEmpty());

    // 有车次但一个席别都没勾：没有可提交的席位，同样没有可提交项。
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("5"));
    core::SelectionContext noSeats;
    noSeats.passengers = QStringList{QStringLiteral("张三")};
    configureTrainPrio(noSeats, true, false, false, false);
    const QVector<QStringList> oneTrain = {train};
    const core::analysis::AnalysisResult noSeatResult =
        core::analysis::analyze(snapshotOf(oneTrain, noSeats));
    QCOMPARE(noSeatResult.train.index, -1);
}

// 复用 tests/fixtures/ticket_normal.txt（56 字段的真实形状记录）跑一遍完整通路，
// 防止余票矩阵的列下标与真实数据格式脱节时只能靠线上抢票才发现。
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
    const core::TrainIdentifyKey fixtureLabel = labelFor(record[ESTATIONTRAINCODE]);
    QCOMPARE(fixtureLabel.trainCode(), record[ESTATIONTRAINCODE]);
    ctx.selectedTrainSet = labelSet(QStringList{record[ESTATIONTRAINCODE]});
    ctx.selectedTrainList = labelList(QStringList{record[ESTATIONTRAINCODE]});
    configureTrainPrio(ctx, true, false, false, false);

    const QVector<QStringList> trains = {record};
    const core::analysis::AnalysisResult result =
        core::analysis::analyze(snapshotOf(trains, ctx));
    QCOMPARE(result.train.index, 0);
    QCOMPARE(int(result.submit.seatTypes.size()), 1);
    QCOMPARE(result.submit.seatTypes[0].first, QStringLiteral("张三"));
    QVERIFY(!result.submit.submitTicketInfo.isEmpty());
    QVERIFY(!result.submit.oldPassengerTicketInfo.isEmpty());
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

// 过滤同城站：只影响表格显示，要求出发站名与到达站名都与查询站名精确相等。
// 站名取自 stationMap（三字码→站名），默认 makeTrain 用的是 BJP/SHH。
void AnalysisTest::trainRowFiltersBySameCityStation()
{
    // 用 12306 的真实电报码：VNP=北京南、BXP=北京西、SHH=上海虹桥、AOH=上海南。
    core::StationCodeMap map;
    map.insert(QStringLiteral("VNP"), QStringLiteral("北京南"));
    map.insert(QStringLiteral("BXP"), QStringLiteral("北京西"));
    map.insert(QStringLiteral("SHH"), QStringLiteral("上海虹桥"));
    map.insert(QStringLiteral("AOH"), QStringLiteral("上海南"));

    QStringList exact = makeTrain(QStringLiteral("G1"));      // VNP->SHH：两边精确匹配
    exact[EFROMSTATIONTELECODE] = QStringLiteral("VNP");
    QStringList sameCity = makeTrain(QStringLiteral("G2"));   // BXP->SHH：出发是同城站
    sameCity[EFROMSTATIONTELECODE] = QStringLiteral("BXP");
    QStringList toSameCity = makeTrain(QStringLiteral("G3")); // VNP->AOH：到达是同城站
    toSameCity[EFROMSTATIONTELECODE] = QStringLiteral("VNP");
    toSameCity[ETOSTATIONTELECODE] = QStringLiteral("AOH");
    const QVector<QStringList> trains = {exact, sameCity, toSameCity};

    // 开关关闭：三趟全显示。
    core::TrainRowRequest off = showAllTypes();
    QCOMPARE(core::TrainRowBuilder::build(trains, map, off).shownCount, 3);

    // 开关开启、两边都精确匹配：只留 G1。
    core::TrainRowRequest on = showAllTypes();
    on.filterSameCityStation = true;
    on.fromStationName = QStringLiteral("北京南");
    on.toStationName = QStringLiteral("上海虹桥");
    const core::TrainRowResult filtered = core::TrainRowBuilder::build(trains, map, on);
    QCOMPARE(filtered.totalCount, 3);
    QCOMPARE(filtered.shownCount, 1);
    QCOMPARE(filtered.rows.size(), 1);
    QCOMPARE(filtered.rows.at(0).trainCode, QStringLiteral("G1"));
    // 汇总按过滤后的车次统计，避免"共查询到 3 趟、已过滤 2 趟"却报 3 趟可预订。
    QCOMPARE(filtered.bookableCount, 1);

    // 查询站名与回包站名是同一套写法时才精确匹配：查"北京"不该命中"北京南"。
    core::TrainRowRequest cityQuery = on;
    cityQuery.fromStationName = QStringLiteral("北京");
    QCOMPARE(core::TrainRowBuilder::build(trains, map, cityQuery).rows.size(), 0);

    // 任一查询站名为空时不启用过滤，避免配置未填就把表格整张清空。
    core::TrainRowRequest missing = on;
    missing.toStationName.clear();
    QCOMPARE(core::TrainRowBuilder::build(trains, map, missing).shownCount, 3);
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

    // M1：显式"全不选"必须隐藏全部车型，不能回落成"全部显示"；
    // 且取消单一字头时不能因 'O' 仍勾选而放行。
    QVector<bool> noneVisible(128, false);
    core::TrainRowRequest noneReq;
    noneReq.types = core::TrainTypeFilter::fromVisibilityVector(noneVisible);
    QVERIFY(!noneReq.types.showsEverything());
    QCOMPARE(core::TrainRowBuilder::build(trains, stationMap(), noneReq).shownCount, 0);

    QVector<bool> noG(128, true);
    noG['G'] = false;
    noG['O'] = true;
    core::TrainRowRequest noGReq;
    noGReq.types = core::TrainTypeFilter::fromVisibilityVector(noG);
    QCOMPARE(core::TrainRowBuilder::build(trains, stationMap(), noGReq).shownCount, 2);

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

void AnalysisTest::trainRowRejectsPathologicalDurationInConstantTime()
{
    // 外部回包可把历时写成 "2147483647:00"：旧实现用 while 循环扣 24 小时，
    // 会在 GUI 线程空转约 8900 万次；strict 解析 + qint64 必须常数时间返回。
    QElapsedTimer timer;
    timer.start();

    core::TrainRowRequest filter = showAllTypes();
    const QVector<QStringList> trains = {
        makeTrain(QStringLiteral("G9"), QStringLiteral("08:00"),
                  QStringLiteral("2147483647:00"))};
    const core::TrainRowResult result =
        core::TrainRowBuilder::build(trains, stationMap(), filter);

    QVERIFY(timer.elapsed() < 1000);
    QCOMPARE(result.rows.size(), 1);
    // 极端但合法的数字不 UB，常数时间算出 89478485 天；非法格式返回 0。
    QCOMPARE(result.rows.at(0).spendDays, 89478485);

    const QVector<QStringList> malformed = {
        makeTrain(QStringLiteral("G9"), QStringLiteral("08:00"),
                  QStringLiteral("2147483647:99"))};
    QCOMPARE(core::TrainRowBuilder::build(malformed, stationMap(), filter)
                 .rows.at(0).spendDays,
             0);
}

void AnalysisTest::controlledTrainNeverEntersTicketOrCandidateRows()
{
    // 表格已把运行图调整车次标成不可订：分析/候补也不得把它塞进提交串。
    QStringList normal = makeTrain(QStringLiteral("G1"));
    QStringList controlled = makeTrain(QStringLiteral("G2"));
    controlled[ECONTROLLEDTRAINFLAG] = QStringLiteral("1");
    controlled[ECANWEBBUY] = QStringLiteral("Y");  // 即使标记可订也不行

    core::TicketQueryResult parsed;
    parsed.trains = {normal, controlled};
    const core::analysis::TicketRows rows = core::analysis::selectTicketRows(parsed, true);

    QCOMPARE(rows.available.size(), 1);
    QCOMPARE(rows.available.at(0)[ESTATIONTRAINCODE], QStringLiteral("G1"));
    QCOMPARE(rows.candidate.size(), 1);
    QCOMPARE(rows.candidate.at(0)[ESTATIONTRAINCODE], QStringLiteral("G1"));
    QCOMPARE(rows.canBooking, 1);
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

// D 字头动卧的票价码是 'F'，12306 查票页 JS 把它归在 SRRB_（动卧），
// 本表与软卧合并为「软卧/动卧」列。曾误归 DeluxeSoftSleeper，
// 结果 D 字头车的动卧票价跑到「高级软卧」列显示。
void AnalysisTest::trainRowDongwoPriceLandsInSoftSleeperColumn()
{
    core::TrainRowRequest filter = showAllTypes();
    filter.showPrice = true;

    QStringList train = makeTrain(QStringLiteral("D705"));
    // 'F'(动卧) + 价格 02345(角，即 234.5 元) + 余票 0010。
    train[EYPINFONEW] = QStringLiteral("F023450010");
    const core::TrainRowResult result =
        core::TrainRowBuilder::build({train}, stationMap(), filter);
    QCOMPARE(result.rows.size(), 1);

    const core::TrainSeatCell *softCell = nullptr;
    const core::TrainSeatCell *deluxeCell = nullptr;
    for (const core::TrainSeatCell &cell : result.rows.at(0).seats) {
        if (cell.bucket == core::PriceBucket::SoftSleeper) {
            softCell = &cell;
        } else if (cell.bucket == core::PriceBucket::DeluxeSoftSleeper) {
            deluxeCell = &cell;
        }
    }
    QVERIFY(softCell);
    QVERIFY(softCell->hasPrice);
    QCOMPARE(softCell->price, 234.5);
    QVERIFY(deluxeCell);
    QVERIFY(!deluxeCell->hasPrice);  // 高级软卧列不应出现动卧票价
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

    // 「X/G 优先」同时覆盖 X、G，不含 D。
    QVERIFY(core::isHighSpeed(QLatin1Char('X')));
    QVERIFY(core::isHighSpeed(QLatin1Char('G')));
    QVERIFY(!core::isHighSpeed(QLatin1Char('D')));
    QVERIFY(!core::isHighSpeed(QLatin1Char('Z')));

    // 「T/K 优先」覆盖 T、K，不再放行 D。
    QVERIFY(core::isTK(QLatin1Char('T')));
    QVERIFY(core::isTK(QLatin1Char('K')));
    QVERIFY(!core::isTK(QLatin1Char('D')));
    QVERIFY(!core::isTK(QLatin1Char('G')));
}

void AnalysisTest::analysisFailsWhenPicksHaveNoMatchingPassenger()
{
    QStringList train = makeTrain(QStringLiteral("G1"));
    setSeat(train, EZENUM, QStringLiteral("2"));

    const core::Passenger selected = makePassenger(
        QStringLiteral("张三"), QStringLiteral("1"),
        QStringLiteral("110101199001011234"), QStringLiteral("13800000000"),
        QStringLiteral("enc-selected"));
    const core::Passenger staleOther = makePassenger(
        QStringLiteral("李四"), QStringLiteral("1"),
        QStringLiteral("110101199202020022"), QStringLiteral("13900000000"),
        QStringLiteral("enc-other"));

    core::SelectionContext ctx;
    ctx.seatTypes = QStringList{QStringLiteral("二等座")};
    ctx.allPassengers = QVector<core::Passenger>{staleOther};
    ctx.passengerItems = QList<core::Passenger>{selected};
    ctx.passengers = QStringList{selected.displayName()};
    ctx.selectedTrainSet = labelSet(QStringList{QStringLiteral("G1")});
    configureTrainPrio(ctx, true, false, false, false);
    configureSeatPrio(ctx, false, true, false, false, false);

    const core::analysis::AnalysisResult result =
        core::analysis::analyze(snapshotOf({train}, ctx));
    QVERIFY(result.hasSelectedTrain());
    QVERIFY(!result.seatPicks.isEmpty());
    QCOMPARE(result.failure, core::analysis::FailureReason::PassengerIdentityMismatch);
    QVERIFY(!result.ok());
    QVERIFY(result.submit.submitTicketInfo.isEmpty());
    QVERIFY(result.submit.oldPassengerTicketInfo.isEmpty());
    QVERIFY(result.submit.seatTypes.isEmpty());
}

QTEST_GUILESS_MAIN(AnalysisTest)


#include "tst_analysis.moc"
