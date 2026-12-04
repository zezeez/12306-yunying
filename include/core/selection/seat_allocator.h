#ifndef CORE_SELECTION_SEAT_ALLOCATOR_H
#define CORE_SELECTION_SEAT_ALLOCATOR_H

#include <QList>
#include <QString>

#include "core/selection/selection_snapshot.h"
#include "core/selection/ticket_matrix.h"

namespace core {
namespace analysis {

// 席别挑选：在一趟车上分掉乘车人。
//
// 这里只产出事实，不产出措辞：quiet 那类"要不要打扰用户"的开关已经跟着
// 日志通道一起搬到了 app 层，core 不再需要知道结果会不会被显示。
class SeatAllocator
{
public:
    // 按快照里的规则挑席别。
    //
    // passengerCount 与 seatTypes 由调用方给：单车次查询（经停查询）用的是
    // 它自己的席别名单与人数，不是用户勾选的那一份。
    static SeatSelection select(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                                int trainIndex, int passengerCount, const QList<QString> &seatTypes);

    // 席别规则解析：由配置快照里的五条优先级开关决定。
    static SeatRule resolveRule(const SeatTypePrioSetting &prio);
};

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_SEAT_ALLOCATOR_H
