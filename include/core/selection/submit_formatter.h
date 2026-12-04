#ifndef CORE_SELECTION_SUBMIT_FORMATTER_H
#define CORE_SELECTION_SUBMIT_FORMATTER_H

#include <QVector>

#include "core/selection/selection_snapshot.h"
#include "core/selection/ticket_matrix.h"

namespace core {
namespace analysis {

// 提交串生成的结果：提交串本身 + 生成过程中产生的事实。
struct SubmitBuild
{
    SubmitInfo info;
    QVector<AnalysisEvent> events;
};

// 提交串生成：把选中的席别与乘车人名单拼出新旧两种格式。
class SubmitFormatter
{
public:
    static SubmitBuild build(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                             int trainIndex, const QVector<SeatPick> &seats);
};

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_SUBMIT_FORMATTER_H
