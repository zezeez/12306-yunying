#include "core/selection/analysis.h"

#include "core/selection/selection_context.h"
#include "core/domain/grab_setting.h"
#include "core/domain/candidate_info.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/domain/train_fields.h"
#include "core/domain/train_prefix.h"

#include <QDebug>
#include <QHash>
#include <QStringList>
#include <climits>
#include <utility>

// 车次/席别选择算法。
//
// 这一层只做算法：给定一份快照，算出选哪趟车、哪个席别、几张票、提交串是什么。
// 它不产出界面文案——措辞由 app 层按 AnalysisEvent 翻译（见
// app/presentation/analysismessages.h）。过去这里既有中文日志字符串，
// 又有一堆输出参数与全局作用域的 Analysis 类，调用方要同时准备五六个变量
// 才能问出结果。
//
// 命名空间：core::analysis。所有对外名字都在这里，不再有全局的 Analysis 类
// 与全局的席别映射函数（那几个函数只是 SeatTypeCatalog 的薄包装）。
namespace core {
namespace analysis {

namespace {

// 余票矩阵的列数来自席别表；列号由 core::SeatTypeCatalog::ticketIndex() 统一换算，
// 不再在本文件里按“枚举值 - EGGNUM”现算。
constexpr int kTicketColumns = core::SeatTypeCatalog::kTicketColumns;

// 余票矩阵里登记的席别字段。
//
// 注意 EYBNUM 不在其中：那一列在车次信息表里没有界面/协议含义，历史实现
// 也一直没有读它，余票矩阵的该列保持 0。改动这里会改变候补判定
// （0 = 售罄可候补，-1 = 未知不可候补）。
const QVector<int> &seatFields()
{
    static const QVector<int> fields = {
        ESWZNUM, ETZNUM, EGGNUM, EZYNUM, EZENUM, EGRNUM, ERWNUM,
        ESRRBNUM, EYWNUM, ERZNUM, EYZNUM, EWZNUM, EQTNUM
    };
    return fields;
}

// 余票矩阵：把车次行里的余票字段读成每席别的票数。
//
// 约定：100 = "有"（充足），0 = 售罄，-1 = 没有这一席别的数据。
QVector<QVector<int>> buildTicketMatrix(const QVector<TrainRowFields> &trains)
{
    QVector<QVector<int>> matrix(trains.size());
    for (int i = 0; i < trains.size(); ++i) {
        const TrainRowFields &row = trains[i];
        QVector<int> columns(kTicketColumns, 0);
        for (int field : seatFields()) {
            const QString &text = row[field];
            int value = -1;
            if (text == QStringLiteral("有")) {
                value = 100;
            } else if (!text.isEmpty() && text != QStringLiteral("无")
                       && text != QStringLiteral("*")) {
                value = text.toInt();
            } else if (!text.isEmpty() && text == QStringLiteral("无")) {
                value = 0;
            }
            columns[core::SeatTypeCatalog::ticketIndex(field)] = value;
        }
        matrix[i] = columns;
    }
    return matrix;
}

// 车次的结构化身份：车次号 + 出发站 + 到达站。
// 三段都取自同一份车站表，因此界面与算法算出来的键永远指向同一趟车。
core::TrainIdentifyKey labelOf(const SelectionSnapshot &snapshot, int index)
{
    const TrainRowFields &row = snapshot.trains[index];
    return core::trainLabel(row[ESTATIONTRAINCODE],
                            snapshot.stationMap.value(row[EFROMSTATIONTELECODE]),
                            snapshot.stationMap.value(row[ETOSTATIONTELECODE]));
}

int ticketCountOf(const QVector<QVector<int>> &matrix, int trainIndex, int column)
{
    if (trainIndex < 0 || trainIndex >= matrix.size()) {
        return -1;
    }
    const QVector<int> &row = matrix[trainIndex];
    if (column < 0 || column >= row.size()) {
        return -1;
    }
    return row[column];
}

// 一个车次在给定席别上的总票数。
int countTickets(const QVector<QVector<int>> &matrix, int trainIndex, const QVector<int> &columns)
{
    int total = 0;
    for (int column : columns) {
        const int count = ticketCountOf(matrix, trainIndex, column);
        if (count > 0) {
            total += count;
        }
    }
    return total;
}

QString seatNameOf(int column)
{
    return core::SeatTypeCatalog::nameOfTicketIndex(column);
}

// 车次挑选：按指定的规则选一趟车。
//
// 四条规则原本是四个几乎一样的成员函数，各自复制了一遍"冻结车次跳过 +
// 余票计数 + 部分提交"的骨架；现在合并成一个带规则参数的函数。
TrainSelection selectTrainByRule(const SelectionSnapshot &snapshot,
                                 const QVector<QVector<int>> &matrix, TrainRule rule,
                                 const QList<QString> &seatTypes,
                                 const QSet<core::TrainIdentifyKey> &selectedTrains, int passengerCount,
                                 const QString &trainCode)
{
    TrainSelection selection;
    selection.rule = rule;

    const SelectionContext &ctx = snapshot.context;
    const TrainPrioSetting &prio = ctx.grabSetting.trainPrio;
    const bool partial = ctx.grabSetting.ticketSetting.partialSubmit;
    const QVector<int> columns = core::SeatTypeCatalog::ticketIndexesOfNames(seatTypes);
    // 指定车次号时，只认那一趟车（经停查询按车次号命中）。
    const auto matchesCode = [&snapshot, &trainCode](int index) {
        return trainCode.isEmpty() || snapshot.trains[index][ESTATIONTRAINCODE] == trainCode;
    };

    switch (rule) {
    case TrainRule::SufficientTicket: {
        // 首选 G/D 与优先时间段。这些条件把候选全筛掉时，整轮重来一次（不带条件）。
        // 旧实现用 goto again 回跳，这里改成两轮循环，语义一致。
        bool applyConditions = true;
        while (true) {
            int best = -1;
            int bestCount = 0;
            bool filteredByCondition = false;
            for (int i = 0; i < snapshot.trains.size(); ++i) {
                const TrainRowFields &row = snapshot.trains[i];
                if (row.empty() || matrix[i].isEmpty()) {
                    continue;
                }
                const core::TrainIdentifyKey label = labelOf(snapshot, i);
                if (ctx.trainFrozen(label)) {
                    continue;
                }
                if (!selectedTrains.contains(label)) {
                    continue;
                }
                if (!matchesCode(i)) {
                    continue;
                }
                if (applyConditions) {
                    if (prio.preferGPrio && !row[ESTATIONTRAINCODE].isEmpty()
                        && !core::isHighSpeed(row[ESTATIONTRAINCODE].at(0))) {
                        filteredByCondition = true;
                        continue;
                    }
                    if (prio.preferDPrio && !row[ESTATIONTRAINCODE].isEmpty()
                        && row[ESTATIONTRAINCODE][0] != 'D') {
                        filteredByCondition = true;
                        continue;
                    }
                    if (prio.preferTimeRangePrio) {
                        const QStringList timeList = row[ESTARTTIME].split(":");
                        const int hour = timeList.size() > 0 ? timeList[0].toInt() : 0;
                        const int minute = timeList.size() > 1 ? timeList[1].toInt() : 0;
                        if (!core::timeInRange(prio, hour, minute)) {
                            filteredByCondition = true;
                            continue;
                        }
                    }
                }
                const int total = countTickets(matrix, i, columns);
                if (total > bestCount) {
                    bestCount = total;
                    best = i;
                }
            }
            if (filteredByCondition && best < 0 && applyConditions) {
                // 条件太紧：去掉条件再来一轮。
                applyConditions = false;
                continue;
            }
            if (best < 0) {
                selection.failure = FailureReason::NoTrainMatched;
                return selection;
            }
            if (!partial && bestCount < passengerCount) {
                selection.failure = FailureReason::NotEnoughTicket;
                return selection;
            }
            selection.index = best;
            return selection;
        }
    }
    case TrainRule::SelectedOrder: {
        // 按用户勾选的顺序取第一趟够票的车；票不够时按余票最多取。
        QHash<core::TrainIdentifyKey, int> indexByLabel;
        for (int i = 0; i < snapshot.trains.size(); ++i) {
            indexByLabel.insert(labelOf(snapshot, i), i);
        }
        int partialBest = -1;
        int partialCount = 0;
        for (const core::TrainIdentifyKey &label : ctx.selectedTrainList) {
            if (ctx.trainFrozen(label)) {
                continue;
            }
            const int index = indexByLabel.value(label, -1);
            if (index < 0) {
                continue;
            }
            if (!matchesCode(index)) {
                continue;
            }
            const int total = countTickets(matrix, index, columns);
            if (total >= passengerCount) {
                selection.index = index;
                return selection;
            }
            if (partial && total > partialCount) {
                partialCount = total;
                partialBest = index;
            }
        }
        if (partialBest >= 0) {
            selection.index = partialBest;
            return selection;
        }
        selection.failure = partial ? FailureReason::NoTrainMatched : FailureReason::NotEnoughTicket;
        return selection;
    }
    case TrainRule::ShortestTravel: {
        // 够票的车里挑行程时间最短的；都不够票时按余票最多取。
        int shortest = -1;
        int shortestHour = INT_MAX;
        int shortestMinute = INT_MAX;
        int partialBest = -1;
        int partialCount = 0;
        for (int i = 0; i < snapshot.trains.size(); ++i) {
            const TrainRowFields &row = snapshot.trains[i];
            if (row.empty() || matrix[i].isEmpty()) {
                continue;
            }
            const core::TrainIdentifyKey label = labelOf(snapshot, i);
            if (ctx.trainFrozen(label)) {
                continue;
            }
            if (!selectedTrains.contains(label)) {
                continue;
            }
            if (!matchesCode(i)) {
                continue;
            }
            const int total = countTickets(matrix, i, columns);
            if (total >= passengerCount) {
                const QStringList travel = row[ESPENDTIME].split(':', Qt::SkipEmptyParts);
                const int hour = travel.size() > 0 ? travel[0].toInt() : INT_MAX;
                const int minute = travel.size() > 1 ? travel[1].toInt() : INT_MAX;
                if (hour < shortestHour || (hour == shortestHour && minute < shortestMinute)) {
                    shortestHour = hour;
                    shortestMinute = minute;
                    shortest = i;
                }
            }
            if (partial && total > partialCount) {
                partialCount = total;
                partialBest = i;
            }
        }
        if (shortest >= 0) {
            selection.index = shortest;
            return selection;
        }
        if (partialBest >= 0) {
            selection.index = partialBest;
            return selection;
        }
        selection.failure = partial ? FailureReason::NoTrainMatched : FailureReason::NotEnoughTicket;
        return selection;
    }
    case TrainRule::EarliestDeparture: {
        // 按发车时间取第一趟够票的车：给定了车次号就只认那个车次号。
        int partialBest = -1;
        int partialCount = 0;
        for (int i = 0; i < snapshot.trains.size(); ++i) {
            const TrainRowFields &row = snapshot.trains[i];
            if (row.empty() || matrix[i].isEmpty()) {
                continue;
            }
            const core::TrainIdentifyKey label = labelOf(snapshot, i);
            if (ctx.trainFrozen(label)) {
                continue;
            }
            if (trainCode.isEmpty()) {
                if (!selectedTrains.contains(label)) {
                    continue;
                }
            } else if (row[ESTATIONTRAINCODE] != trainCode) {
                continue;
            }
            const int total = countTickets(matrix, i, columns);
            if (total >= passengerCount) {
                selection.index = i;
                return selection;
            }
            if (partial && total > partialCount) {
                partialCount = total;
                partialBest = i;
            }
        }
        if (partialBest >= 0) {
            selection.index = partialBest;
            return selection;
        }
        selection.failure = partial ? FailureReason::NoTrainMatched : FailureReason::NotEnoughTicket;
        return selection;
    }
    }
    selection.failure = FailureReason::NoTrainMatched;
    return selection;
}

// 车次挑选：规则由配置快照决定。
TrainRule ruleOf(const TrainPrioSetting &prio)
{
    if (prio.sufficientTicketPrio) {
        return TrainRule::SufficientTicket;
    }
    if (prio.strictTrainPrio) {
        return TrainRule::SelectedOrder;
    }
    if (prio.travelTimeShortPrio) {
        return TrainRule::ShortestTravel;
    }
    if (prio.strictStartTimePrio) {
        return TrainRule::EarliestDeparture;
    }
    return TrainRule::SufficientTicket;
}

// 席别挑选：规则由配置快照决定。
SeatRule seatRuleOf(const SeatTypePrioSetting &prio)
{
    if (prio.sufficientSeatTypePrio) {
        return SeatRule::SufficientFirst;
    }
    if (prio.strictSeatTypePrio) {
        return SeatRule::SelectedOrder;
    }
    if (prio.priceLowSeatTypePrioWhensufficient) {
        return SeatRule::CheapestWhenSufficient;
    }
    if (prio.priceLowSeatTypePrio) {
        return SeatRule::CheapestFirst;
    }
    return SeatRule::MostExpensiveFirst;
}

// 价格由低到高 / 由高到低的席别顺序。
QVector<int> priceOrderedColumns(const QList<QString> &names)
{
    return core::SeatTypeCatalog::ticketIndexesOfNames(names);
}

void appendSeatPick(SeatSelection &selection, QVector<AnalysisEvent> &events, int column,
                    int ticketCount, int taken)
{
    SeatPick pick;
    pick.column = column;
    pick.name = seatNameOf(column);
    pick.ticketCount = ticketCount;
    pick.taken = taken;
    selection.picks.append(pick);

    AnalysisEvent event;
    event.kind = AnalysisEvent::Kind::SeatPicked;
    event.seatColumn = column;
    event.seatName = pick.name;
    event.ticketCount = ticketCount;
    event.taken = taken;
    events.append(event);
}

// 余票充足的席别优先：先取余票最多的那个，剩余人数再按勾选顺序补第二个。
void pickSufficientFirst(const QVector<QVector<int>> &matrix, int trainIndex,
                          const QVector<int> &columns, int passengerCount, SeatSelection &selection,
                          QVector<AnalysisEvent> &events)
{
    const QVector<int> &row = matrix[trainIndex];
    // 余票矩阵是只读输入：本次选择在本地预算上扣减，同一份解析结果重复调用
    // 得到相同答案（旧实现直接改矩阵，第二次调用会选到别的席别）。
    QVector<int> budget = row;

    int ticketMax = 0;
    int ticketTypeMax = -1;
    for (int column : columns) {
        const int count = budget[column];
        if (count > ticketMax) {
            ticketMax = count;
            ticketTypeMax = column;
        }
    }
    if (ticketMax > 0) {
        appendSeatPick(selection, events, ticketTypeMax, ticketMax,
                       ticketMax > passengerCount ? passengerCount : ticketMax);
        budget[ticketTypeMax] -= ticketMax;
    }
    // 座位最多的席别余票仍然不足，选择第二个席别（比如二等座，一等座）
    if (ticketMax < passengerCount) {
        int remain = passengerCount - ticketMax;
        for (int column : columns) {
            const int count = budget[column];
            if (count > 0) {
                appendSeatPick(selection, events, column, count, count > remain ? remain : count);
                remain -= count;
                if (remain <= 0) {
                    break;
                }
            }
        }
        // remain 还大于 0 说明勾选了余票不足部分提交
        if (remain > 0) {
            AnalysisEvent event;
            event.kind = AnalysisEvent::Kind::SeatTakesInsufficient;
            events.append(event);
        }
    }
}

// 按给定的席别顺序取，够人数就停。
void pickByOrder(const QVector<QVector<int>> &matrix, int trainIndex, const QVector<int> &columns,
                 int passengerCount, SeatSelection &selection, QVector<AnalysisEvent> &events)
{
    const QVector<int> &row = matrix[trainIndex];
    int remain = passengerCount;
    for (int column : columns) {
        const int count = row[column];
        if (count > 0) {
            appendSeatPick(selection, events, column, count, count > remain ? remain : count);
            remain -= count;
            if (remain <= 0) {
                break;
            }
        }
    }
    if (remain > 0) {
        AnalysisEvent event;
        event.kind = AnalysisEvent::Kind::SeatTakesInsufficient;
        events.append(event);
    }
}

// 按价格顺序取（价格低优先或价格高优先）。
void pickByPriceOrder(const QVector<QVector<int>> &matrix, int trainIndex,
                      const QVector<int> &selectedColumns, const QVector<int> &priceColumns,
                      int passengerCount, SeatSelection &selection, QVector<AnalysisEvent> &events)
{
    const QVector<int> &row = matrix[trainIndex];
    int remain = passengerCount;
    for (int column : priceColumns) {
        if (!selectedColumns.contains(column)) {
            continue;
        }
        const int count = row[column];
        if (count > 0) {
            appendSeatPick(selection, events, column, count, count > remain ? remain : count);
            remain -= count;
            if (remain <= 0) {
                break;
            }
        }
    }
    if (remain > 0) {
        AnalysisEvent event;
        event.kind = AnalysisEvent::Kind::SeatTakesInsufficient;
        events.append(event);
    }
}

SelectedTrain describeTrain(const SelectionSnapshot &snapshot, int index)
{
    SelectedTrain train;
    const TrainRowFields &row = snapshot.trains[index];
    train.valid = true;
    train.index = index;
    train.row = row;
    train.label = labelOf(snapshot, index);
    train.startStation = snapshot.stationMap.value(row[ESTARTSTATIONTELECODE]);
    train.endStation = snapshot.stationMap.value(row[EENDSTATIONTELECODE]);
    train.fromStation = snapshot.stationMap.value(row[EFROMSTATIONTELECODE]);
    train.toStation = snapshot.stationMap.value(row[ETOSTATIONTELECODE]);
    return train;
}

// 席别挑选与提交串生成都需要余票矩阵；公开入口各自建一份矩阵，
// 组合入口（analyze）只建一次并透传下去。
//
// 这里只产出事实，不产出措辞：quiet 那类"要不要打扰用户"的开关已经跟着
// 日志通道一起搬到了 app 层，core 不再需要知道结果会不会被显示。
void selectSeatTypesWith(const SelectionSnapshot &snapshot, const QVector<QVector<int>> &matrix,
                          int trainIndex, int passengerCount, const QList<QString> &seatTypes,
                          SeatSelection &selection, QVector<AnalysisEvent> &events)
{
    if (trainIndex < 0 || trainIndex >= matrix.size()) {
        return;
    }
    const QVector<int> &row = matrix[trainIndex];
    const QVector<int> columns = core::SeatTypeCatalog::ticketIndexesOfNames(seatTypes);
    const SeatRule rule = seatRuleOf(snapshot.context.grabSetting.seatTypePrio);
    selection.rule = rule;

    // 事实：采用了哪条席别规则。
    AnalysisEvent ruleEvent;
    ruleEvent.kind = AnalysisEvent::Kind::SeatRuleApplied;
    ruleEvent.seatRule = rule;
    events.append(ruleEvent);

    switch (rule) {
    case SeatRule::SufficientFirst:
        pickSufficientFirst(matrix, trainIndex, columns, passengerCount, selection, events);
        break;
    case SeatRule::SelectedOrder:
        pickByOrder(matrix, trainIndex, columns, passengerCount, selection, events);
        break;
    case SeatRule::CheapestWhenSufficient: {
        const QVector<int> cheapFirst = priceOrderedColumns(
            {QStringLiteral("无座"), QStringLiteral("硬座"), QStringLiteral("二等座"),
             QStringLiteral("一等座"), QStringLiteral("优选一等座"), QStringLiteral("软座"),
             QStringLiteral("硬卧"), QStringLiteral("特等座"), QStringLiteral("商务座"),
             QStringLiteral("软卧"), QStringLiteral("高级软卧"), QStringLiteral("动卧")});
        bool hit = false;
        for (int column : cheapFirst) {
            if (!columns.contains(column)) {
                continue;
            }
            // 余票充足，即显示为有
            if (row[column] == 100) {
                appendSeatPick(selection, events, column, 100, passengerCount);
                hit = true;
                break;
            }
        }
        if (!hit) {
            // 没有价格低的席别是充足的，退回"余票充足优先"。
            // 退回这件事本身也是一条事实：界面要说明为什么改了规则。
            AnalysisEvent fallback;
            fallback.kind = AnalysisEvent::Kind::SeatRuleApplied;
            fallback.seatRule = SeatRule::SufficientFirst;
            events.append(fallback);
            pickSufficientFirst(matrix, trainIndex, columns, passengerCount, selection, events);
        }
        break;
    }
    case SeatRule::CheapestFirst: {
        const QVector<int> cheapFirst = priceOrderedColumns(
            {QStringLiteral("无座"), QStringLiteral("硬座"), QStringLiteral("二等座"),
             QStringLiteral("一等座"), QStringLiteral("优选一等座"), QStringLiteral("软座"),
             QStringLiteral("硬卧"), QStringLiteral("特等座"), QStringLiteral("商务座"),
             QStringLiteral("软卧"), QStringLiteral("高级软卧"), QStringLiteral("动卧")});
        pickByPriceOrder(matrix, trainIndex, columns, cheapFirst, passengerCount, selection, events);
        break;
    }
    case SeatRule::MostExpensiveFirst: {
        const QVector<int> expensiveFirst = priceOrderedColumns(
            {QStringLiteral("动卧"), QStringLiteral("高级软卧"), QStringLiteral("软卧"),
             QStringLiteral("商务座"), QStringLiteral("特等座"), QStringLiteral("硬卧"),
             QStringLiteral("软座"), QStringLiteral("优选一等座"), QStringLiteral("一等座"),
             QStringLiteral("二等座"), QStringLiteral("硬座"), QStringLiteral("无座")});
        pickByPriceOrder(matrix, trainIndex, columns, expensiveFirst, passengerCount, selection,
                         events);
        break;
    }
    }
}

SubmitInfo buildSubmitInfoWith(const SelectionSnapshot &snapshot, const QVector<QVector<int>> &matrix,
                                int trainIndex, const QVector<SeatPick> &seats,
                                QVector<AnalysisEvent> &events)
{
    SubmitInfo info;
    const SelectionContext &ctx = snapshot.context;
    const QStringList &passengers = ctx.passengers;
    QString submitStr;
    QString oldStr;
    int idx = 0;

    for (int i = 0; i < seats.size(); ++i) {
        if (i >= passengers.size()) {
            break;
        }
        if (idx >= passengers.size()) {
            break;
        }
        const SeatPick &pick = seats[i];
        QChar code = core::SeatTypeCatalog::submitCodeOfTicketIndex(pick.column);
        if (code == QChar('0')) {
            AnalysisEvent event;
            event.kind = AnalysisEvent::Kind::SeatTypeUnsupported;
            event.seatColumn = pick.column;
            event.seatName = pick.name;
            events.append(event);
            info.unsupportedSeatTypes.append(pick.name);
            continue;
        }
        // 无座
        if (code == QChar('W')) {
            code = ticketCountOf(matrix, trainIndex, core::SeatTypeCatalog::ticketIndex(EZENUM))
                           != -1
                       ? QChar('O')
                       : QChar('1'); // 二等座 : 硬座
        }
        for (int k = 0; k < pick.taken; ++k) {
            if (idx >= passengers.size()) {
                break;
            }
            int j = 0;
            for (; j < ctx.allPassengers.size(); ++j) {
                if (ctx.allPassengers[j].passName == passengers[idx]) {
                    break;
                }
            }
            if (j >= ctx.allPassengers.size()) {
                idx++;
                continue;
            }
            info.seatTypes.append(QPair<QString, QChar>(ctx.allPassengers[j].passName, code));
            const QString passType =
                ctx.grabSetting.isStudent
                    ? ctx.allPassengers[j].passType
                    : (ctx.allPassengers[j].passType == QStringLiteral("3") ? QStringLiteral("1")
                                                                            : ctx.allPassengers[j].passType);
            submitStr.append(QStringLiteral("%1,0,%2,%3,%4,%5,%6,N,%7_")
                                 .arg(code, passType,
                                      ctx.allPassengers[j].passName.toUtf8().toPercentEncoding(),
                                      ctx.allPassengers[j].passIdTypeCode,
                                      ctx.allPassengers[j].passIdNo, ctx.allPassengers[j].mobile,
                                      ctx.allPassengers[j].allEncStr));
            oldStr.append(QStringLiteral("%1,%2,%3,%4_")
                              .arg(ctx.allPassengers[j].passName.toUtf8().toPercentEncoding(),
                                   ctx.allPassengers[j].passIdTypeCode, ctx.allPassengers[j].passIdNo,
                                   passType));
            idx++;
        }
    }
    if (submitStr.length() > 0) {
        submitStr.truncate(submitStr.length() - 1);
    }
    submitStr.replace(QStringLiteral(","), QStringLiteral("%2C"));
    oldStr.replace(QStringLiteral(","), QStringLiteral("%2C"));

    info.submitTicketInfo = submitStr;
    info.oldPassengerTicketInfo = oldStr;
    return info;
}

} // namespace

// ——————————————————————————————————————————————————————————————
// 对外入口
// ——————————————————————————————————————————————————————————————

TrainSelection selectTrain(const SelectionSnapshot &snapshot, const QString &trainCode,
                            std::optional<TrainRule> rule)
{
    const QVector<QVector<int>> matrix = buildTicketMatrix(snapshot.trains);
    const TrainPrioSetting &prio = snapshot.context.grabSetting.trainPrio;
    if (!rule.has_value() && !prio.sufficientTicketPrio && !prio.strictTrainPrio
        && !prio.travelTimeShortPrio && !prio.strictStartTimePrio) {
        // 四条规则都没开：没有可用的挑选方式，直接判定为没选到。
        TrainSelection selection;
        selection.failure = FailureReason::NoTrainMatched;
        return selection;
    }
    return selectTrainByRule(snapshot, matrix, rule.value_or(ruleOf(prio)),
                             snapshot.context.seatTypes, snapshot.context.selectedTrainSet,
                             snapshot.context.passengers.size(), trainCode);
}

SeatSelection selectSeatTypes(const SelectionSnapshot &snapshot, int trainIndex, int passengerCount,
                               const QList<QString> &seatTypes)
{
    const QVector<QVector<int>> matrix = buildTicketMatrix(snapshot.trains);
    SeatSelection selection;
    selectSeatTypesWith(snapshot, matrix, trainIndex, passengerCount, seatTypes, selection,
                        selection.events);
    return selection;
}

SubmitInfo buildSubmitInfo(const SelectionSnapshot &snapshot, int trainIndex,
                            const QVector<SeatPick> &seats)
{
    const QVector<QVector<int>> matrix = buildTicketMatrix(snapshot.trains);
    QVector<AnalysisEvent> events;
    return buildSubmitInfoWith(snapshot, matrix, trainIndex, seats, events);
}

AnalysisResult analyze(const SelectionSnapshot &snapshot)
{
    AnalysisResult result;
    const QVector<QVector<int>> matrix = buildTicketMatrix(snapshot.trains);
    result.ticketMatrix = matrix;

    const int passengerCount = snapshot.context.passengers.size();
    const TrainSelection trainSelection =
        selectTrainByRule(snapshot, matrix, ruleOf(snapshot.context.grabSetting.trainPrio),
                          snapshot.context.seatTypes, snapshot.context.selectedTrainSet,
                          passengerCount, QString());
    result.trainRule = trainSelection.rule;
    result.events += trainSelection.events;
    if (trainSelection.index < 0) {
        result.failure = trainSelection.failure == FailureReason::None
                             ? FailureReason::NoTrainMatched
                             : trainSelection.failure;
        return result;
    }
    result.train = describeTrain(snapshot, trainSelection.index);

    AnalysisEvent ruleEvent;
    ruleEvent.kind = AnalysisEvent::Kind::TrainRuleApplied;
    ruleEvent.trainRule = trainSelection.rule;
    result.events.append(ruleEvent);

    AnalysisEvent trainEvent;
    trainEvent.kind = AnalysisEvent::Kind::TrainSelected;
    trainEvent.trainRule = trainSelection.rule;
    trainEvent.trainCode = result.train.row[ESTATIONTRAINCODE];
    result.events.append(trainEvent);

    SeatSelection seatSelection;
    selectSeatTypesWith(snapshot, matrix, trainSelection.index, passengerCount,
                         snapshot.context.seatTypes, seatSelection, result.events);
    result.seatRule = seatSelection.rule;
    result.seatPicks = seatSelection.picks;
    if (seatSelection.picks.isEmpty()) {
        result.failure = FailureReason::NoSeatBookable;
    }

    // 旧实现即使没选到席别也会生成提交信息（得到空串），调用方据此提示失败。
    QVector<AnalysisEvent> submitEvents;
    result.submit = buildSubmitInfoWith(snapshot, matrix, trainSelection.index,
                                        seatSelection.picks, submitEvents);
    result.events += submitEvents;
    AnalysisEvent submitEvent;
    submitEvent.kind = AnalysisEvent::Kind::SubmitInfoGenerated;
    result.events.append(submitEvent);
    if (result.submit.submitTicketInfo.isEmpty() && !result.submit.unsupportedSeatTypes.isEmpty()) {
        result.failure = FailureReason::UnsupportedSeatType;
    }
    return result;
}

AnalysisResult analyzeSingleTrain(const SelectionSnapshot &snapshot, const QString &trainCode,
                                   const QList<QString> &seatTypes, int passengerCount)
{
    AnalysisResult result;
    const QVector<QVector<int>> matrix = buildTicketMatrix(snapshot.trains);
    result.ticketMatrix = matrix;

    // 这条路径只认给定的车次号，与用户勾选的车次无关：走"按发车时间"那条规则。
    const TrainSelection trainSelection =
        selectTrainByRule(snapshot, matrix, TrainRule::EarliestDeparture, seatTypes,
                          QSet<core::TrainIdentifyKey>(), passengerCount, trainCode);
    result.trainRule = trainSelection.rule;
    result.events += trainSelection.events;
    if (trainSelection.index < 0) {
        result.failure = trainSelection.failure == FailureReason::None
                             ? FailureReason::TrainNotFound
                             : trainSelection.failure;
        return result;
    }
    result.train = describeTrain(snapshot, trainSelection.index);

    SeatSelection seatSelection;
    selectSeatTypesWith(snapshot, matrix, trainSelection.index, passengerCount, seatTypes,
                         seatSelection, result.events);
    result.seatRule = seatSelection.rule;
    result.seatPicks = seatSelection.picks;
    if (seatSelection.picks.isEmpty()) {
        result.failure = FailureReason::NoSeatBookable;
    }
    return result;
}

CandidateResult analyzeCandidate(const SelectionSnapshot &snapshot, const QString &date,
                                 const QList<QString> &seatTypes,
                                 const QSet<core::TrainIdentifyKey> &trains)
{
    CandidateResult result;
    const QVector<QVector<int>> matrix = buildTicketMatrix(snapshot.trains);
    const QVector<int> columns = core::SeatTypeCatalog::ticketIndexesOfNames(seatTypes);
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
        if (!trains.contains(labelOf(snapshot, i))) {
            continue;
        }
        CandidateTrainInfo trainInfo;
        for (int column : columns) {
            // 其他 and 无座
            if (column == core::SeatTypeCatalog::ticketIndex(EQTNUM)
                || column == core::SeatTypeCatalog::ticketIndex(EWZNUM)) {
                continue;
            }
            const int count = ticketCountOf(matrix, i, column);
            if (count == 0 || (count != -1 && forceCandidate)) {
                // 用列下标反查提交码，避免“未知席别名被跳过”后与名称列表错位
                const QChar code = core::SeatTypeCatalog::submitCodeOfTicketIndex(column);
                if (code != QChar('0')) {
                    if (row[ECANDIDATESEATLIMIT].contains(code)) {
                        AnalysisEvent event;
                        event.kind = AnalysisEvent::Kind::CandidateSeatSkipped;
                        event.seatColumn = column;
                        event.seatName = seatNameOf(column);
                        event.trainCode = row[ESTATIONTRAINCODE];
                        result.events.append(event);
                        continue;
                    }
                    trainInfo.trainCode = row[ESTATIONTRAINCODE];
                    trainInfo.secretStr = row[ESECRETSTR];
                    trainInfo.seatType.append(code);
                    snapshot.context.recordCandidateSeatType(code);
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
        result.candidateInfo = info;
        result.hasCandidate = true;
    }
    return result;
}

} // namespace analysis
} // namespace core

namespace core {

// 车次发车时间是否落在“优先时间段”内。
// 等价于原先 ConfigData::isTimeInRange，但只依赖配置快照，便于在 core 内测试。
bool timeInRange(const TrainPrioSetting &prio, int hour, int minute)
{
    const TimeRange &range = prio.timeRange;
    if (hour < range.beginHour || hour > range.endHour) {
        return false;
    }
    if (range.beginHour == range.endHour) {
        return minute >= range.beginMinute && minute <= range.endMinute;
    }
    if (hour == range.beginHour) {
        return minute >= range.beginMinute;
    }
    if (hour == range.endHour) {
        return minute <= range.endMinute;
    }
    return true;
}

} // namespace core
