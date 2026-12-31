#include "core/selection/analysis.h"

#include "core/domain/candidate_info.h"
#include "core/domain/order_limits.h"
#include "core/domain/query_date.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/ticket_count.h"
#include "core/domain/train_fields.h"

#include <QDebug>

// 车次/席别选择算法的组合入口。
//
// 这一层只做编排：把快照交给 TrainSelector 选车次、交给 SeatAllocator 分席别、
// 交给 SubmitFormatter 拼提交串，然后把三段事实合成一份 AnalysisResult。
// 算法本身在三个单元里（train_selector / seat_allocator / submit_formatter）。
//
// 它不产出界面文案——措辞由 app 层按 AnalysisEvent 翻译（见
// app/presentation/analysismessages.h）。失效场景：这里既有中文日志字符串，
// 又有一堆输出参数与全局作用域的 Analysis 类，调用方要同时准备五六个变量
// 才能问出结果。
namespace core {
namespace analysis {

namespace {

// 选中的车次对应的事实：采用了哪条规则、选中了哪趟车。
void appendTrainFacts(AnalysisResult &result, const TrainSelection &trainSelection)
{
    AnalysisEvent ruleEvent;
    ruleEvent.kind = AnalysisEvent::Kind::TrainRuleApplied;
    ruleEvent.trainRule = trainSelection.rule;
    result.events.append(ruleEvent);

    AnalysisEvent trainEvent;
    trainEvent.kind = AnalysisEvent::Kind::TrainSelected;
    trainEvent.trainRule = trainSelection.rule;
    trainEvent.trainCode = result.train.row[ESTATIONTRAINCODE];
    result.events.append(trainEvent);
}

// 席别分配的事实 + 失败判定。
void applySeatSelection(AnalysisResult &result, const SeatSelection &seatSelection)
{
    result.seatRule = seatSelection.rule;
    result.seatPicks = seatSelection.picks;
    result.events += seatSelection.events;
    if (seatSelection.picks.isEmpty()) {
        result.failure = FailureReason::NoSeatBookable;
    }
}

// 学生票模式只保留官网允许学生票的席别（普速硬座/硬卧/无座，动车组二等座/
// 一等座/动卧），剔除商务座、软卧等。
// 在选车、分席别、候补之前统一收敛，避免上层只改一处导致席别与提交串漂移。
QList<QString> filterStudentSeatTypes(const QList<QString> &seatTypes, bool studentTicket)
{
    if (!studentTicket) {
        return seatTypes;
    }
    QList<QString> allowed;
    for (const QString &name : seatTypes) {
        if (core::SeatTypeCatalog::isStudentTicketSeatName(name)) {
            allowed.append(name);
        }
    }
    return allowed;
}

QList<QString> effectiveSeatTypes(const SelectionSnapshot &snapshot, const QString &date)
{
    return filterStudentSeatTypes(
        snapshot.context.seatTypes,
        core::studentTicketEnabled(snapshot.context.grabSetting.isStudent, date));
}

// initDc 的 maxTicketNum：超过单笔订单人数上限直接判失败，不静默截断乘客。
bool checkPassengerLimit(AnalysisResult &result, int passengerCount)
{
    if (passengerCount <= core::kMaxPassengersPerOrder) {
        return true;
    }
    AnalysisEvent event;
    event.kind = AnalysisEvent::Kind::PassengerLimitExceeded;
    event.detail = QString::number(passengerCount);
    result.events.append(event);
    result.failure = FailureReason::TooManyPassengers;
    return false;
}

bool hasEvent(const QVector<AnalysisEvent> &events, AnalysisEvent::Kind kind)
{
    for (const AnalysisEvent &event : events) {
        if (event.kind == kind) {
            return true;
        }
    }
    return false;
}

// 唯一结论收口：不允许 "picks 非空但提交串为空" 被当成成功静默吞掉。
// 选择数（picks.taken 之和）、身份匹配数（submit.seatTypes）、提交串条数
// 必须三者相等；否则整体判失败并清掉残缺的提交串，终止本轮下单。
void finalizeSubmitResult(AnalysisResult &result, const SelectionSnapshot &snapshot)
{
    if (result.failure != FailureReason::None || result.seatPicks.isEmpty()) {
        return;
    }
    if (hasEvent(result.events, AnalysisEvent::Kind::PassengerLimitExceeded)) {
        result.failure = FailureReason::TooManyPassengers;
        result.submit.submitTicketInfo.clear();
        result.submit.oldPassengerTicketInfo.clear();
        result.submit.seatTypes.clear();
        return;
    }
    if (hasEvent(result.events, AnalysisEvent::Kind::SeatTypeNotAllowed)) {
        result.failure = FailureReason::StudentSeatNotAllowed;
        result.submit.submitTicketInfo.clear();
        result.submit.oldPassengerTicketInfo.clear();
        result.submit.seatTypes.clear();
        return;
    }
    int expected = 0;
    for (const SeatPick &pick : result.seatPicks) {
        expected += qMax(0, pick.taken);
    }
    expected = qMin(expected, snapshot.context.passengerItems.size());
    const int matched = result.submit.seatTypes.size();
    const int submitCount = result.submit.submitTicketInfo.isEmpty()
        ? 0 : result.submit.submitTicketInfo.split(QLatin1Char('_'), Qt::SkipEmptyParts).size();
    const int oldCount = result.submit.oldPassengerTicketInfo.isEmpty()
        ? 0 : result.submit.oldPassengerTicketInfo.split(QLatin1Char('_'), Qt::SkipEmptyParts).size();

    if (expected > 0 &&
        (matched != expected || submitCount != expected || oldCount != expected)) {
        result.failure = result.submit.unsupportedSeatTypes.isEmpty()
            ? FailureReason::PassengerIdentityMismatch
            : FailureReason::UnsupportedSeatType;
        result.submit.submitTicketInfo.clear();
        result.submit.oldPassengerTicketInfo.clear();
        result.submit.seatTypes.clear();
        return;
    }
    if (expected == 0 && (result.submit.submitTicketInfo.isEmpty() ||
                          !result.submit.unsupportedSeatTypes.isEmpty())) {
        result.failure = result.submit.unsupportedSeatTypes.isEmpty()
            ? FailureReason::PassengerIdentityMismatch
            : FailureReason::UnsupportedSeatType;
    }
}

} // namespace

AnalysisResult analyze(const SelectionSnapshot &snapshot)
{
    AnalysisResult result;
    const TicketMatrix matrix = buildTicketMatrix(snapshot.trains);
    result.ticketMatrix = matrix;

    const int passengerCount = snapshot.context.selectedPassengerCount();
    if (!checkPassengerLimit(result, passengerCount)) {
        return result;
    }
    const QList<QString> seatTypes =
        effectiveSeatTypes(snapshot, snapshot.context.tourDate);
    const TrainSelection trainSelection =
        TrainSelector::select(snapshot, matrix,
                              TrainSelector::resolveRule(snapshot.context.grabSetting.trainPrio,
                                                        std::nullopt),
                              seatTypes, snapshot.context.selectedTrainSet,
                              passengerCount, QString());
    result.trainRule = trainSelection.rule;
    result.events += trainSelection.events;
    if (trainSelection.index < 0) {
        result.failure = trainSelection.failure == FailureReason::None
                             ? FailureReason::NoTrainMatched
                             : trainSelection.failure;
        return result;
    }
    result.train = TrainSelector::describe(snapshot, trainSelection.index);
    appendTrainFacts(result, trainSelection);

    const SeatSelection seatSelection = SeatAllocator::select(snapshot, matrix, trainSelection.index,
                                                               passengerCount,
                                                               seatTypes);
    applySeatSelection(result, seatSelection);

    // 失效场景：即使没选到席别也会生成提交信息（得到空串），调用方据此提示失败。
    const SubmitBuild submit = SubmitFormatter::build(snapshot, matrix, trainSelection.index,
                                                      seatSelection.picks);
    result.submit = submit.info;
    result.events += submit.events;
    AnalysisEvent submitEvent;
    submitEvent.kind = AnalysisEvent::Kind::SubmitInfoGenerated;
    result.events.append(submitEvent);
    finalizeSubmitResult(result, snapshot);
    return result;
}

AnalysisResult analyzeSingleTrain(const SelectionSnapshot &snapshot, const QString &trainCode,
                                   const QList<QString> &seatTypes, int passengerCount)
{
    AnalysisResult result;
    const TicketMatrix matrix = buildTicketMatrix(snapshot.trains);
    result.ticketMatrix = matrix;

    if (!checkPassengerLimit(result, passengerCount)) {
        return result;
    }
    const QList<QString> allowedSeatTypes = filterStudentSeatTypes(
        seatTypes,
        core::studentTicketEnabled(snapshot.context.grabSetting.isStudent,
                                   snapshot.context.tourDate));
    // 这条路径只认给定的车次号，与用户勾选的车次无关：走"按发车时间"那条规则。
    const TrainSelection trainSelection =
        TrainSelector::select(snapshot, matrix, TrainRule::EarliestDeparture, allowedSeatTypes,
                              QSet<core::TrainIdentifyKey>(), passengerCount, trainCode);
    result.trainRule = trainSelection.rule;
    result.events += trainSelection.events;
    if (trainSelection.index < 0) {
        result.failure = trainSelection.failure == FailureReason::None
                             ? FailureReason::TrainNotFound
                             : trainSelection.failure;
        return result;
    }
    result.train = TrainSelector::describe(snapshot, trainSelection.index);

    const SeatSelection seatSelection = SeatAllocator::select(snapshot, matrix, trainSelection.index,
                                                               passengerCount, allowedSeatTypes);
    applySeatSelection(result, seatSelection);
    return result;
}

CandidateResult analyzeCandidate(const SelectionSnapshot &snapshot, const QString &date,
                                 const QList<QString> &seatTypes,
                                 const QSet<core::TrainIdentifyKey> &trains)
{
    CandidateResult result;
    const TicketMatrix matrix = buildTicketMatrix(snapshot.trains);
    const QList<QString> allowedSeatTypes = filterStudentSeatTypes(
        seatTypes,
        core::studentTicketEnabled(snapshot.context.grabSetting.isStudent, date));
    const QVector<int> columns = core::SeatTypeCatalog::ticketIndexesOfNames(allowedSeatTypes);
    const bool forceCandidate = snapshot.context.candidateSetting.forceCandidate;

    CandidateDateInfo info;
    for (int i = 0; i < snapshot.trains.size(); ++i) {
        const TrainRowFields &row = snapshot.trains[i];
        // 防御性契约：调用方绕过解析器直接塞行时，宁可整行跳过，
        // 也不要按越界下标去判断「是不是候补车次」。
        if (!row.satisfies(core::kTrainRowSeatFields)) {
            qWarning() << "skip candidate row: needs" << core::kTrainRowSeatFields
                       << "fields, got" << row.size();
            continue;
        }
        if (row[ESECRETSTR].isEmpty()) {
            continue;
        }
        if (row[ECANDIDATETRAINFLAG] != QStringLiteral("1")) {
            continue;
        }
        if (!trains.contains(trainLabelOf(snapshot, i))) {
            continue;
        }
        CandidateTrainInfo trainInfo;
        for (int column : columns) {
            // 其他 and 无座
            if (column == core::SeatTypeCatalog::ticketIndex(EQTNUM)
                || column == core::SeatTypeCatalog::ticketIndex(EWZNUM)) {
                continue;
            }
            const core::TicketCount count(ticketCountOf(matrix, i, column));
            if (count.isSoldOut() || (!count.isUnknown() && forceCandidate)) {
                // 用列下标反查提交码，避免“未知席别名被跳过”后与名称列表错位
                const QChar code = core::SeatTypeCatalog::submitCodeOfTicketIndex(column);
                if (code != core::SeatTypeCatalog::unsupportedCode()) {
                    if (row[ECANDIDATESEATLIMIT].contains(code)) {
                        AnalysisEvent event;
                        event.kind = AnalysisEvent::Kind::CandidateSeatSkipped;
                        event.seatColumn = column;
                        event.seatName = core::SeatTypeCatalog::nameOfTicketIndex(column);
                        event.trainCode = row[ESTATIONTRAINCODE];
                        result.events.append(event);
                        continue;
                    }
                    trainInfo.trainCode = row[ESTATIONTRAINCODE];
                    trainInfo.secretStr = row[ESECRETSTR];
                    trainInfo.seatType.append(code);
                    // 发现的席别只作为事实返回：调用方在分析结束后统一提交。
                    // 不得在这里回调 app/net 写回，否则同一事实有两条路径。
                    result.discoveredSeatTypes.append(code);
                }
            }
        }
        if (!trainInfo.seatType.isEmpty()) {
            info.train.append(trainInfo);
            info.date = date;
            info.hasUpdate = true;
        }
    }
    if (!info.train.isEmpty()) {
        result.candidateInfo = std::move(info);
        result.hasCandidate = true;
    }
    return result;
}

} // namespace analysis
} // namespace core
