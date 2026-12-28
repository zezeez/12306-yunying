#ifndef CORE_SELECTION_ANALYSIS_BATCH_H
#define CORE_SELECTION_ANALYSIS_BATCH_H

#include <QList>
#include <QMap>
#include <QMetaType>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/domain/candidate_info.h"
#include "core/domain/submit_draft.h"
#include "core/domain/train_identify_key.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/selection/analysis_result.h"
#include "core/selection/seat_choice.h"
#include "core/selection/selection_snapshot.h"

namespace core {
namespace analysis {

// 运行时候补分析开关：配置开了候补、且本次抓票会话尚未候补成功时才分析候补。
// 候补兑现后必须关闭，否则后续查询结果会继续产出候选、重新下第二笔候补单。
// 纯函数便于独立验证三种组合（未开/已成功/都满足）。
inline bool wantCandidateAnalysis(bool candidateEnabled, bool candidateSucceeded)
{
    return candidateEnabled && !candidateSucceeded;
}

// 一次查询所需的分析输入：界面在发起查询时冻结成纯值，随查询命令交给网络线程。
//
// 车次行与站名表不在输入里——它们由 net 层在同一份回包里解析出来后补齐，
// 这样「回包 + 分析」是一次完成的动作，不需要 GUI 再发一条通知。
// candidateSnapshot.trains / ticketSnapshot.trains / stationMap 由 net 层填充。
struct AnalysisRequest
{
    // 结果代次：界面发起查询时 +1，用来丢弃迟到的一轮结果。
    quint64 generation = 0;
    // 这轮查询是否处于抢票模式：非抢票只渲染，不做分析也不触发下单。
    bool grabMode = false;
    bool wantTicket = false;
    bool wantCandidate = false;
    // prioCandidate：先算候补，命中就不再算选车；其余情况相反。
    bool candidateFirst = false;
    // 仅候补模式：知道了候补已完成这件事后，GUI 会请求停止抓票。
    // 这里只携带事实位，真正的停止动作仍由界面发起。
    bool onlyCandidate = false;

    // 候补分析参数（选车参数已经在 candidateSnapshot/ticketSnapshot 里）
    QString date;
    QList<QString> seatTypes;
    QSet<core::TrainIdentifyKey> trains;

    // 收敛：下单/候补/补查命令所需的界面选择，在发起查询时按值冻结进来。
    // 网络线程分析完成后直接用这些值组装命令，不再回 GUI 读快照。
    QMap<QChar, core::SeatChoice> seatChoices;   // 席别码 → 选座/铺
    QMap<QString, QString> trainNoMap;           // 车次号 → 12306 内部编号
    // 本轮是否允许在分析未命中时补查经停站（查询条件变化后由界面置起）。
    bool requeryMidStation = false;
    // 余票查询的空闲传输超时（ms）：0 表示沿用传输层默认 10s。
    // 抢票轮询按当前节拍收紧到 clamp(间隔+1000, 2500, 5000)，避免黑洞节点
    // 让单飞名额空等满 10s、连续丢掉多拍。
    int transferTimeoutMs = 0;

    SelectionSnapshot candidateSnapshot;
    SelectionSnapshot ticketSnapshot;
};

// 分析结果：只含事实，回到界面线程后由 app 层翻译成文案与动作。
struct AnalysisOutcome
{
    quint64 generation = 0;
    bool candidateFirst = false;
    bool ticketAttempted = false;
    bool candidateAttempted = false;
    AnalysisResult ticket;
    CandidateResult candidate;
};

// 回包里的车次行按「可预订 / 候选」分好，界面不再重复筛一遍。
struct TicketRows
{
    QVector<QStringList> available;  // ECANWEBBUY == "Y" 的行
    QVector<QStringList> candidate;  // 所有可提交（secretStr 非空）的行
    int canBooking = 0;
};
TicketRows selectTicketRows(const core::TicketQueryResult &result, bool wantCandidate);

// net 层在同一次回包里产出的完整结果：原始回包 + 分析事实 + 渲染所需的行。
// GUI 只消费这一份值对象，不再为了拿分析结果另行发通知。
struct TicketQueryAnalysis
{
    quint64 generation = 0;
    core::TicketQueryResult result;
    QVector<QStringList> availableTrain;
    AnalysisOutcome outcome;
    bool grabMode = false;
    bool onlyCandidate = false;

    bool isEmpty() const { return result.isEmpty(); }
};

// 纯函数：按 request 里的先后与短路规则跑分析，不读全局、不回调、不写界面。
AnalysisOutcome analyzeBatch(const AnalysisRequest &request);

// 下单/候补/补查命令的冻结值对象：网络线程在回包分析后由 buildFlowCommands()
// 一次产出，直接投递给订单流与经停查询，不再回 GUI 读界面状态。
// 一个结构同时承载所有命令，是按 outcome.candidateFirst 决定的先后顺序执行的
// 一组动作；字段的 has* 标志表示这一项是否要执行。
struct FlowCommands
{
    quint64 generation = 0;
    // 候补优先时先执行候补命令，否则先执行购票命令。
    bool candidateFirst = false;

    // 候补发现的席别（一次统一 addCandidateSeatType）。
    QVector<QChar> candidateSeatTypes;
    // 候补入队命令。
    bool hasCandidateEntry = false;
    CandidateDateInfo candidateEntry;

    // 购票提交命令：draft + 冻结的选座快照。
    bool hasSubmit = false;
    SubmitTicketDraft submitDraft;
    QChar submitSeatType;
    QString submitSeats;
    int submitBedLow = 0;
    int submitBedMiddle = 0;
    int submitBedHigh = 0;

    // 经停补查命令：分析未命中且本轮允许补查时产出。
    bool hasMidStationRequery = false;
    QList<core::TrainIdentifyKey> midSelectedTrains;
    QMap<QString, QString> midTrainNoMap;
    QList<QString> midSelectedSeatTypes;
    int midPassengerCount = 0;

    bool empty() const
    {
        return candidateSeatTypes.isEmpty() && !hasCandidateEntry && !hasSubmit &&
               !hasMidStationRequery;
    }
};

// 纯函数：把回包分析结果与发起时冻结的输入翻译成一组命令。
// 不读全局、不碰控件、不投递；只消费 analysis 与 request 两个值对象。
// 所有界面选择（选座、车次号映射、选车/选人）都来自 request 的冻结快照。
FlowCommands buildFlowCommands(const TicketQueryAnalysis &analysis,
                               const AnalysisRequest &request);

} // namespace analysis
} // namespace core

Q_DECLARE_METATYPE(core::analysis::FlowCommands)

Q_DECLARE_METATYPE(core::analysis::TicketQueryAnalysis)

#endif // CORE_SELECTION_ANALYSIS_BATCH_H
