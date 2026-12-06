#include "core/selection/train_selector.h"

#include "core/domain/seat_type_catalog.h"
#include "core/domain/train_description.h"
#include "core/domain/train_prefix.h"

#include <QHash>
#include <QStringList>

#include <climits>

namespace core {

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

namespace analysis {

TrainCandidateFilter::TrainCandidateFilter(const SelectionSnapshot &snapshot,
                                           const TicketMatrix &matrix,
                                           const QSet<core::TrainIdentifyKey> &selectedTrains,
                                           const QString &trainCode)
    : m_snapshot(snapshot),
      m_matrix(matrix),
      m_selectedTrains(selectedTrains),
      m_trainCode(trainCode)
{
}

core::TrainIdentifyKey TrainCandidateFilter::labelOf(int index) const
{
    return trainLabelOf(m_snapshot, index);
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
        const QStringList timeList = row[ESTARTTIME].split(":");
        const int hour = timeList.size() > 0 ? timeList[0].toInt() : 0;
        const int minute = timeList.size() > 1 ? timeList[1].toInt() : 0;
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
    // 旧实现里 selectTrain 与 analyze 各走一半——前者判"没选到"，后者回落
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
        // 首选 X/G 或 T/K 与优先时间段。这些条件把候选全筛掉时，整轮重来一次（不带条件）。
        // 旧实现用 goto again 回跳，这里是同一语义的两轮循环。
        bool applyConditions = true;
        while (true) {
            int best = -1;
            int bestCount = 0;
            bool filteredByCondition = false;
            for (int i = 0; i < snapshot.trains.size(); ++i) {
                if (!filter.acceptsChecked(i)) {
                    continue;
                }
                if (applyConditions && !filter.matchesPreference(i)) {
                    filteredByCondition = true;
                    continue;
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
            // 空行没有身份，别进映射（旧实现会把它算成一个空键）。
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
