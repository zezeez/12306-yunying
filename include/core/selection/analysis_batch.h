#ifndef CORE_SELECTION_ANALYSIS_BATCH_H
#define CORE_SELECTION_ANALYSIS_BATCH_H

#include <QList>
#include <QSet>
#include <QString>

#include "core/domain/train_identify_key.h"
#include "core/selection/analysis_result.h"
#include "core/selection/selection_snapshot.h"

namespace core {
namespace analysis {

// 一次查询结果要做的全部分析，作为一条命令投递到网络线程。
//
// 输入/输出都是值：调用方在界面线程把选择模型、配置和车次行读成快照后投递，
// 算法在网络线程算完，再把 AnalysisOutcome 这个纯值结果送回界面。
// 这样同一份算法在 GUI 与候选流程里走同一条执行路径，界面线程不再被
// 上千行车次的筛选占用。
struct AnalysisRequest
{
    // 结果代次：界面用它丢弃迟到的一轮分析，避免旧结果覆盖新结果。
    quint64 generation = 0;
    bool wantTicket = false;
    bool wantCandidate = false;
    // prioCandidate：先算候补，命中就不再算选车；其余情况相反。
    bool candidateFirst = false;

    // 候补分析参数（选车参数已经在 candidateSnapshot/ticketSnapshot 里）
    QString date;
    QList<QString> seatTypes;
    QSet<core::TrainIdentifyKey> trains;

    SelectionSnapshot candidateSnapshot;
    SelectionSnapshot ticketSnapshot;
};

// 分析结果：只含事实，投递回界面线程后由 app 层翻译成文案与动作。
struct AnalysisOutcome
{
    quint64 generation = 0;
    bool candidateFirst = false;
    bool ticketAttempted = false;
    bool candidateAttempted = false;
    AnalysisResult ticket;
    CandidateResult candidate;
};

// 纯函数：按 request 里的先后与短路规则跑分析，不读全局、不回调、不写界面。
AnalysisOutcome analyzeBatch(const AnalysisRequest &request);

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_ANALYSIS_BATCH_H
