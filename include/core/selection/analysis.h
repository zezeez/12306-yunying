#ifndef CORE_SELECTION_ANALYSIS_H
#define CORE_SELECTION_ANALYSIS_H

#include <QList>
#include <QSet>
#include <QString>
#include <QVector>

#include "core/protocol/stationcodemap.h"
#include "core/protocol/train_row_fields.h"
#include "core/selection/analysis_result.h"
#include "core/selection/seat_allocator.h"
#include "core/selection/selection_context.h"
#include "core/selection/selection_snapshot.h"
#include "core/selection/submit_formatter.h"
#include "core/selection/ticket_matrix.h"
#include "core/selection/train_selector.h"

// 车次/席别选择算法。
//
// 过去这里是全局作用域的 class Analysis：一堆出参（提交串、席别向量、给用户看的
// 消息串）加一个必须先手工初始化的余票矩阵，调用方要同时准备五六个变量才能
// 问出"选哪趟车、哪个席别、几张票"。消息串把计算结果和展示措辞混在一起，
// 措辞却写死在 core 里。
//
// 现在算法拆成三个单元，各管一件事：
//   * core::analysis::TrainSelector  —— 选车次（共享候选过滤流水线）；
//   * core::analysis::SeatAllocator  —— 在一趟车上分席别；
//   * core::analysis::SubmitFormatter —— 拼提交串。
// 三个单元的输入是不可变的 SelectionSnapshot，输出是显式的 AnalysisResult
// （车次、余票矩阵、席别分配、提交串、失败原因、结构化事实）。措辞不在这里
// ——app 层按 facts 翻译成界面文案。
namespace core {
namespace analysis {

// 一步到位：选车次 → 选席别 → 生成提交串。
AnalysisResult analyze(const SelectionSnapshot &snapshot);

// 单车次查询（经停查询用）：只认给定的车次号，不看用户勾选的车次。
// 与 analyze() 一样返回结构化事实，要不要展示由 app 层决定。
AnalysisResult analyzeSingleTrain(const SelectionSnapshot &snapshot, const QString &trainCode,
                                   const QList<QString> &seatTypes, int passengerCount);

// 候补分析：在车次里找可以候补的席别。
CandidateResult analyzeCandidate(const SelectionSnapshot &snapshot, const QString &date,
                                 const QList<QString> &seatTypes,
                                 const QSet<core::TrainIdentifyKey> &trains);

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_ANALYSIS_H
