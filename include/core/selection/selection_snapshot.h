#ifndef CORE_SELECTION_SELECTION_SNAPSHOT_H
#define CORE_SELECTION_SELECTION_SNAPSHOT_H

#include <QList>
#include <QSet>
#include <QString>
#include <QVector>

#include <optional>

#include "core/protocol/stationcodemap.h"
#include "core/protocol/train_row_fields.h"
#include "core/selection/analysis_result.h"
#include "core/selection/selection_context.h"

// 车次/席别选择算法的输入与中间结果。
//
// 这些类型原先住在 core/selection/analysis.h 里，和对外入口（analyze 等）
// 混在一起。拆成 TrainSelector / SeatAllocator / SubmitFormatter 三个单元
// 之后，它们成了三个单元共同的词汇表，单独成头更合适——analysis.h 仍然
// 包含本头，外部调用方不需要改。
namespace core {
namespace analysis {

// 一次选择的输入快照：算法能看到的一切。
//
// 它是不可变值：同一份快照重复分析得到同一份结果，余票矩阵也不在分析过程中
// 被扣减（每个选席别的步骤都在自己的预算副本上算）。
struct SelectionSnapshot
{
    QVector<TrainRowFields> trains;
    SelectionContext context;
    core::StationCodeMap stationMap;
};

// 车次挑选的结果。
struct TrainSelection
{
    int index = -1;  // 选中的车次下标；-1 = 没选到
    TrainRule rule = TrainRule::SufficientTicket;
    FailureReason failure = FailureReason::None;
    QVector<AnalysisEvent> events;
};

// 席别挑选的结果。
struct SeatSelection
{
    QVector<SeatPick> picks;
    SeatRule rule = SeatRule::SufficientFirst;
    QVector<AnalysisEvent> events;
};

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_SELECTION_SNAPSHOT_H
