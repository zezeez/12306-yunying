#include "core/selection/seat_allocator.h"

#include "core/domain/seat_type_catalog.h"
#include "core/domain/ticket_count.h"

namespace core {
namespace analysis {

namespace {

QString seatNameOf(int column)
{
    return core::SeatTypeCatalog::nameOfTicketIndex(column);
}

void appendSeatPick(SeatSelection &selection, int column, int ticketCount, int taken)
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
    selection.events.append(event);
}

void appendInsufficient(SeatSelection &selection)
{
    AnalysisEvent event;
    event.kind = AnalysisEvent::Kind::SeatTakesInsufficient;
    selection.events.append(event);
}

// 余票充足的席别优先：先取余票最多的那个，剩余人数再按勾选顺序补第二个。
void pickSufficientFirst(const TicketMatrix &matrix, int trainIndex,
                          const QVector<int> &columns, int passengerCount, SeatSelection &selection)
{
    const TicketMatrix::Row row = matrix[trainIndex];
    // 余票矩阵是只读输入：本次选择在本地预算上扣减，同一份解析结果重复调用
    // 得到相同答案（失效场景：直接改矩阵，第二次调用会选到别的席别）。
    QVector<int> budget = row.toVector();

    int ticketMax = 0;
    int ticketTypeMax = -1;
    for (int column : columns) {
        const int count = budget[column];
        if (count > ticketMax) {
            ticketMax = count;
            ticketTypeMax = column;
        }
    }
    if (core::TicketCount(ticketMax).hasTickets()) {
        appendSeatPick(selection, ticketTypeMax, ticketMax,
                       ticketMax > passengerCount ? passengerCount : ticketMax);
        budget[ticketTypeMax] -= ticketMax;
    }
    // 座位最多的席别余票仍然不足，选择第二个席别（比如二等座，一等座）
    if (ticketMax < passengerCount) {
        int remain = passengerCount - ticketMax;
        for (int column : columns) {
            const int count = budget[column];
            if (core::TicketCount(count).hasTickets()) {
                appendSeatPick(selection, column, count, count > remain ? remain : count);
                remain -= count;
                if (remain <= 0) {
                    break;
                }
            }
        }
        // remain 还大于 0 说明勾选了余票不足部分提交
        if (remain > 0) {
            appendInsufficient(selection);
        }
    }
}

// 按给定的席别顺序取，够人数就停。
void pickByOrder(const TicketMatrix &matrix, int trainIndex, const QVector<int> &columns,
                 int passengerCount, SeatSelection &selection)
{
    const TicketMatrix::Row row = matrix[trainIndex];
    int remain = passengerCount;
    for (int column : columns) {
        const int count = row[column];
        if (core::TicketCount(count).hasTickets()) {
            appendSeatPick(selection, column, count, count > remain ? remain : count);
            remain -= count;
            if (remain <= 0) {
                break;
            }
        }
    }
    if (remain > 0) {
        appendInsufficient(selection);
    }
}

// 按价格顺序取（价格低优先或价格高优先）。
void pickByPriceOrder(const TicketMatrix &matrix, int trainIndex,
                      const QVector<int> &selectedColumns, const QVector<int> &priceColumns,
                      int passengerCount, SeatSelection &selection)
{
    const TicketMatrix::Row row = matrix[trainIndex];
    int remain = passengerCount;
    for (int column : priceColumns) {
        if (!selectedColumns.contains(column)) {
            continue;
        }
        const int count = row[column];
        if (core::TicketCount(count).hasTickets()) {
            appendSeatPick(selection, column, count, count > remain ? remain : count);
            remain -= count;
            if (remain <= 0) {
                break;
            }
        }
    }
    if (remain > 0) {
        appendInsufficient(selection);
    }
}

} // namespace

SeatRule SeatAllocator::resolveRule(const SeatTypePrioSetting &prio)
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

SeatSelection SeatAllocator::select(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                                     int trainIndex, int passengerCount,
                                     const QList<QString> &seatTypes)
{
    SeatSelection selection;
    if (trainIndex < 0 || trainIndex >= matrix.size()) {
        return selection;
    }
    const TicketMatrix::Row row = matrix[trainIndex];
    const QVector<int> columns = core::SeatTypeCatalog::ticketIndexesOfNames(seatTypes);
    const SeatRule rule = resolveRule(snapshot.context.grabSetting.seatTypePrio);
    selection.rule = rule;

    // 事实：采用了哪条席别规则。
    AnalysisEvent ruleEvent;
    ruleEvent.kind = AnalysisEvent::Kind::SeatRuleApplied;
    ruleEvent.seatRule = rule;
    selection.events.append(ruleEvent);

    switch (rule) {
    case SeatRule::SufficientFirst:
        pickSufficientFirst(matrix, trainIndex, columns, passengerCount, selection);
        break;
    case SeatRule::SelectedOrder:
        pickByOrder(matrix, trainIndex, columns, passengerCount, selection);
        break;
    case SeatRule::CheapestWhenSufficient: {
        // 价格顺序来自 core::SeatTypeCatalog 的 priceRank，不在这里抄一份。
        const QVector<int> cheapFirst = core::SeatTypeCatalog::priceOrderIndexes();
        bool hit = false;
        for (int column : cheapFirst) {
            if (!columns.contains(column)) {
                continue;
            }
            // 余票充足，即显示为有
            if (core::TicketCount(row[column]).isPlenty()) {
                appendSeatPick(selection, column, core::TicketCount::kPlenty, passengerCount);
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
            selection.events.append(fallback);
            pickSufficientFirst(matrix, trainIndex, columns, passengerCount, selection);
        }
        break;
    }
    case SeatRule::CheapestFirst: {
        const QVector<int> cheapFirst = core::SeatTypeCatalog::priceOrderIndexes();
        pickByPriceOrder(matrix, trainIndex, columns, cheapFirst, passengerCount, selection);
        break;
    }
    case SeatRule::MostExpensiveFirst: {
        const QVector<int> expensiveFirst = core::SeatTypeCatalog::expensiveOrderIndexes();
        pickByPriceOrder(matrix, trainIndex, columns, expensiveFirst, passengerCount, selection);
        break;
    }
    }
    return selection;
}

} // namespace analysis
} // namespace core
