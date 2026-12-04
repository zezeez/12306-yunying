#ifndef CORE_SELECTION_ANALYSIS_H
#define CORE_SELECTION_ANALYSIS_H

#include <QList>
#include <QSet>
#include <QString>
#include <QVector>

#include <optional>

#include "core/protocol/stationcodemap.h"
#include "core/protocol/train_row_fields.h"
#include "core/selection/analysis_result.h"
#include "core/selection/selection_context.h"

// 车次/席别选择算法。
//
// 过去这里是全局作用域的 class Analysis：一堆出参（提交串、席别向量、给用户看的
// 消息串）加一个必须先手工初始化的余票矩阵，调用方要同时准备五六个变量才能
// 问出"选哪趟车、哪个席别、几张票"。消息串把计算结果和展示措辞混在一起，
// 措辞却写死在 core 里。
//
// 现在是一组 core::analysis 下的自由函数：输入是不可变的 SelectionSnapshot，
// 输出是显式的 AnalysisResult（车次、余票矩阵、席别分配、提交串、失败原因、
// 结构化事实）。措辞不在这里——app 层按 facts 翻译成界面文案。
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

// 按快照里的规则挑车次。
//
// rule 留空表示用配置快照（trainPrio）里的规则；trainCode 非空表示只认该车次号
// （经停查询按车次号命中）。
TrainSelection selectTrain(const SelectionSnapshot &snapshot, const QString &trainCode = QString(),
                            std::optional<TrainRule> rule = std::nullopt);

// 按 context.grabSetting.seatTypePrio 里的规则挑席别。
// passengerCount 与 seatTypes 由调用方给：单车次查询（经停查询）用的是它自己
// 的席别名单与人数，不是用户勾选的那一份。
SeatSelection selectSeatTypes(const SelectionSnapshot &snapshot, int trainIndex, int passengerCount,
                               const QList<QString> &seatTypes);

// 生成提交串：按选中的席别与乘车人名单拼出新旧两种格式。
SubmitInfo buildSubmitInfo(const SelectionSnapshot &snapshot, int trainIndex,
                            const QVector<SeatPick> &seats);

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
