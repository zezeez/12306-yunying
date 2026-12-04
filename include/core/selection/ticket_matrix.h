#ifndef CORE_SELECTION_TICKET_MATRIX_H
#define CORE_SELECTION_TICKET_MATRIX_H

#include <QVector>

#include "core/domain/train_identify_key.h"
#include "core/selection/selection_snapshot.h"

namespace core {
namespace analysis {

// 余票矩阵：[车次下标][余票矩阵列号] → 余票数。
//
// 约定：100 = "有"（充足），0 = 售罄，-1 = 没有这一席别的数据。
// 它是**只读输入**：分析过程不扣减它，每个取票的步骤都在自己的预算副本上算，
// 所以同一份快照重复分析得到同一份答案。
using TicketMatrix = QVector<QVector<int>>;

// 从车次行构建余票矩阵。
//
// 读哪些列由 core::SeatTypeCatalog 决定（有显示名的席别才登记），
// 不再由调用方各写一份字段清单。
TicketMatrix buildTicketMatrix(const QVector<TrainRowFields> &trains);

// 某一格余票数；车次下标或列号越界返回 -1。
int ticketCountOf(const TicketMatrix &matrix, int trainIndex, int column);

// 某车次在若干列上的总票数（负数不计，即"没有这一席别的数据"）。
int countTickets(const TicketMatrix &matrix, int trainIndex, const QVector<int> &columns);

// 车次的结构化身份：车次号 + 出发站 + 到达站。
// 三段都取自同一份车站表，因此界面与算法算出来的键永远指向同一趟车。
core::TrainIdentifyKey trainLabelOf(const SelectionSnapshot &snapshot, int index);

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_TICKET_MATRIX_H
