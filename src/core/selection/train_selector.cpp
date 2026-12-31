#include "core/selection/train_selector.h"

#include "core/domain/seat_type_catalog.h"
#include "core/domain/train_description.h"
#include "core/domain/train_prefix.h"
#include "core/domain/time_window.h"

#include <QChar>
#include <QHash>
#include <QStringList>
#include <QStringView>

#include <climits>

namespace core {

bool timeInRange(const TrainPrioSetting &prio, int hour, int minute)
{
    // 区间规则只有一份（core/domain/time_window.h）：旧配置里的 endHour=24
    // 在这里被夹回 23，end <= begin 则按跨日区间处理。
    const TimeRange &range = prio.timeRange;
    const TimeWindow window = normalizeTimeWindow(range.beginHour, range.beginMinute,
                                                   range.endHour, range.endMinute);
    return timeInWindow(window, hour, minute);
}

namespace analysis {

namespace {

// 复刻 QString::split(':', KeepEmptyParts) 取前两段 toInt 的语义：
// 以第一个冒号切两段，任一段缺省视为 0（空串 toInt 亦为 0），零分配。
void keepEmptyHourMinute(QStringView text, int *hour, int *minute)
{
    const qsizetype sep = text.indexOf(QLatin1Char(':'));
    if (sep < 0) {
        *hour = text.toInt();
        *minute = 0;
        return;
    }
    *hour = text.left(sep).toInt();
    const qsizetype tail = text.indexOf(QLatin1Char(':'), sep + 1);
    *minute = (tail < 0 ? text.mid(sep + 1) : text.mid(sep + 1, tail - sep - 1)).toInt();
}

// 复刻 split(':', SkipEmptyParts) 取前两段 toInt 的语义：跳空段、缺省 INT_MAX。
void skipEmptyHourMinute(QStringView text, int *hour, int *minute)
{
    *hour = INT_MAX;
    *minute = INT_MAX;
    qsizetype from = 0;
    int part = 0;
    while (from <= text.size() && part < 2) {
        const qsizetype sep = text.indexOf(QLatin1Char(':'), from);
        const qsizetype end = sep < 0 ? text.size() : sep;
        if (end > from) {
            const int value = text.mid(from, end - from).toInt();
            if (part == 0) {
                *hour = value;
            } else {
                *minute = value;
            }
            ++part;
        }
        if (sep < 0) {
            break;
        }
        from = sep + 1;
    }
}

} // namespace

TrainCandidateFilter::TrainCandidateFilter(const SelectionSnapshot &snapshot,
                                           const TicketMatrix &matrix,
                                           const QSet<core::TrainIdentifyKey> &selectedTrains,
                                           const QString &trainCode)
    : m_snapshot(snapshot),
      m_matrix(matrix),
      m_selectedTrains(selectedTrains),
      m_trainCode(trainCode)
{
    // 一次算好每行的身份，后续 accepts/acceptsChecked 只读缓存。
    m_labels.reserve(snapshot.trains.size());
    for (int i = 0; i < snapshot.trains.size(); ++i) {
        m_labels.append(trainLabelOf(snapshot, i));
    }
}

core::TrainIdentifyKey TrainCandidateFilter::labelOf(int index) const
{
    if (index < 0 || index >= m_labels.size()) {
        return core::TrainIdentifyKey();
    }
    return m_labels.at(index);
}

bool TrainCandidateFilter::accepts(int index) const
{
    if (index < 0 || index >= m_snapshot.trains.size()) {
        return false;
    }
    const TrainRowFields &row = m_snapshot.trains[index];
    // 空行没有身份也没有余票，跳过。
    if (row.empty() || index >= m_matrix.size() || m_matrix[index].isEmpty()) {
        return false;
    }
    // 指定车次号时只认那一趟车（经停查询按车次号命中）。
    if (!m_trainCode.isEmpty() && row[ESTATIONTRAINCODE] != m_trainCode) {
        return false;
    }
    // 冻结车次不参与本轮挑选。
    return !m_snapshot.context.trainFrozen(labelOf(index));
}

bool TrainCandidateFilter::acceptsChecked(int index) const
{
    if (!accepts(index)) {
        return false;
    }
    return m_selectedTrains.contains(labelOf(index));
}

bool TrainCandidateFilter::matchesPreference(int index) const
{
    const TrainPrioSetting &prio = m_snapshot.context.grabSetting.trainPrio;
    const TrainRowFields &row = m_snapshot.trains[index];
    if (prio.preferGPrio && !row[ESTATIONTRAINCODE].isEmpty()
        && !core::isHighSpeed(row[ESTATIONTRAINCODE].at(0))) {
        return false;
    }
    if (prio.preferDPrio && !row[ESTATIONTRAINCODE].isEmpty()
        && !core::isTK(row[ESTATIONTRAINCODE].at(0))) {
        return false;
    }
    if (prio.preferTimeRangePrio) {
        int hour = 0;
        int minute = 0;
        keepEmptyHourMinute(QStringView(row[ESTARTTIME]), &hour, &minute);
        if (!core::timeInRange(prio, hour, minute)) {
            return false;
        }
    }
    return true;
}

TrainRule TrainSelector::resolveRule(const TrainPrioSetting &prio, std::optional<TrainRule> explicitRule)
{
    if (explicitRule.has_value()) {
        return *explicitRule;
    }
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
    // 四条开关一条都没开：回落到「余票充足优先」。
    // 既有实现里 selectTrain 与 analyze 各走一半——前者判"没选到"，后者回落
    // 到余票充足，同一个配置两种结果。现在只有这一条路径。
    return TrainRule::SufficientTicket;
}

SelectedTrain TrainSelector::describe(const SelectionSnapshot &snapshot, int index)
{
    SelectedTrain train;
    const TrainRowFields &row = snapshot.trains[index];
    train.valid = true;
    train.index = index;
    train.row = row;
    train.label = trainLabelOf(snapshot, index);
    train.startStation = snapshot.stationMap.value(row[ESTARTSTATIONTELECODE]);
    train.endStation = snapshot.stationMap.value(row[EENDSTATIONTELECODE]);
    train.fromStation = snapshot.stationMap.value(row[EFROMSTATIONTELECODE]);
    train.toStation = snapshot.stationMap.value(row[ETOSTATIONTELECODE]);
    return train;
}

TrainSelection TrainSelector::select(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                                     TrainRule rule, const QList<QString> &seatTypes,
                                     const QSet<core::TrainIdentifyKey> &selectedTrains,
                                     int passengerCount, const QString &trainCode)
{
    TrainSelection selection;
    selection.rule = rule;

    const SelectionContext &ctx = snapshot.context;
    const bool partial = ctx.grabSetting.ticketSetting.partialSubmit;
    const QVector<int> columns = core::SeatTypeCatalog::ticketIndexesOfNames(seatTypes);
    const TrainCandidateFilter filter(snapshot, matrix, selectedTrains, trainCode);

    switch (rule) {
    case TrainRule::SufficientTicket: {
        // 首选 X/G 或 T/K 与优先时间段。条件把候选全筛掉时，失效场景：去掉条件整表
        // 重扫一遍（goto again）。这里在一遍里同时记两个最优：带条件的与不带
        // 条件的，只在"带条件一个都没选上且确有候选被条件挡掉"时取后者，语义
        // 与原两轮循环一致（含 total==0 不算选中、条件未挡掉就不回落）。
        int bestWithCond = -1;
        int bestWithCondCount = 0;
        int bestAny = -1;
        int bestAnyCount = 0;
        bool filteredByCondition = false;
        for (int i = 0; i < snapshot.trains.size(); ++i) {
            if (!filter.acceptsChecked(i)) {
                continue;
            }
            const int total = countTickets(matrix, i, columns);
            if (total > bestAnyCount) {
                bestAnyCount = total;
                bestAny = i;
            }
            if (!filter.matchesPreference(i)) {
                filteredByCondition = true;
                continue;
            }
            if (total > bestWithCondCount) {
                bestWithCondCount = total;
                bestWithCond = i;
            }
        }
        int best = bestWithCond;
        int bestCount = bestWithCondCount;
        if (best < 0 && filteredByCondition) {
            // 条件太紧：等价于既有语义去掉条件后的第二轮结果。
            best = bestAny;
            bestCount = bestAnyCount;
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
    case TrainRule::SelectedOrder: {
        // 按用户勾选的顺序取第一趟够票的车；票不够时按余票最多取。
        QHash<core::TrainIdentifyKey, int> indexByLabel;
        for (int i = 0; i < snapshot.trains.size(); ++i) {
            // 空行没有身份，别进映射（失效场景：会把它算成一个空键）。
            if (snapshot.trains[i].empty()) {
                continue;
            }
            indexByLabel.insert(trainLabelOf(snapshot, i), i);
        }
        int partialBest = -1;
        int partialCount = 0;
        for (const core::TrainIdentifyKey &label : ctx.selectedTrainList) {
            const int index = indexByLabel.value(label, -1);
            if (index < 0) {
                continue;
            }
            if (!filter.accepts(index)) {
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
            if (!filter.acceptsChecked(i)) {
                continue;
            }
            const TrainRowFields &row = snapshot.trains[i];
            const int total = countTickets(matrix, i, columns);
            if (total >= passengerCount) {
                int hour = INT_MAX;
                int minute = INT_MAX;
                skipEmptyHourMinute(QStringView(row[ESPENDTIME]), &hour, &minute);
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
        // 按发车时间取第一趟够票的车：给定了车次号就只认那个车次号，
        // 此时不看用户勾选（经停查询查的就是那一趟）。
        const bool requireChecked = trainCode.isEmpty();
        int partialBest = -1;
        int partialCount = 0;
        for (int i = 0; i < snapshot.trains.size(); ++i) {
            const bool accepted = requireChecked ? filter.acceptsChecked(i) : filter.accepts(i);
            if (!accepted) {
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

} // namespace analysis
} // namespace core
