#ifndef CORE_SELECTION_TICKET_MATRIX_H
#define CORE_SELECTION_TICKET_MATRIX_H

#include <QVector>

#include "core/domain/ticket_count.h"
#include "core/domain/train_identify_key.h"
#include "core/selection/selection_snapshot.h"

namespace core {
namespace analysis {

// 余票矩阵：[车次下标][余票矩阵列号] → 余票数。
//
// 约定见 core::TicketCount：kPlenty 表示“有”（充足），kSoldOut 表示售罄，
// kUnknown 表示没有这一席别的数据。
// 它是**只读输入**：分析过程不扣减它，每个取票的步骤都在自己的预算副本上算，
// 所以同一份快照重复分析得到同一份答案。
using TicketMatrix = QVector<QVector<int>>;

// 从车次行构建余票矩阵。
//
// 读哪些列由 core::SeatTypeCatalog 决定（有显示名的席别才登记），
// 不再由调用方各写一份字段清单。
TicketMatrix buildTicketMatrix(const QVector<TrainRowFields> &trains);

// 某一格余票数；车次下标或列号越界返回 core::TicketCount::kUnknown。
int ticketCountOf(const TicketMatrix &matrix, int trainIndex, int column);

// 某车次在若干列上的总票数（售罄/无数据不计，其余真实累加）。
// 用于按总量挑最充足的车次：两列“有”要胜过一列“有”加一列少量余票。
// kPlenty 取 10000，列数有限，累加离 int 溢出还很远。
int countTickets(const TicketMatrix &matrix, int trainIndex, const QVector<int> &columns);

// 车次的结构化身份：车次号 + 出发站 + 到达站。
// 三段都取自同一份车站表，因此界面与算法算出来的键永远指向同一趟车。
core::TrainIdentifyKey trainLabelOf(const SelectionSnapshot &snapshot, int index);

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_TICKET_MATRIX_H
