#include "app/controllers/queryrequestbuilder.h"

#include "core/config/configdata.h"
#include "core/selection/analysis_batch.h"
#include "core/selection/selection_context.h"

namespace app {

core::analysis::AnalysisRequest buildQueryRequest(const ConfigData &config,
                                                  const core::SelectionContext &selection,
                                                  quint64 generation,
                                                  bool grabbing,
                                                  bool candidateSucceeded,
                                                  bool requeryMidStation)
{
    core::analysis::AnalysisRequest input;
    input.generation = generation;
    input.date = config.getUserConfig().tourDate;
    input.seatTypes = selection.seatTypes;
    input.trains = selection.selectedTrainSet;
    input.candidateSnapshot.context = selection;
    input.ticketSnapshot.context = selection;
    // 把乘车日期一并冻结进快照：学生票日期窗口与提交票种都按这份日期判定。
    input.candidateSnapshot.context.tourDate = input.date;
    input.ticketSnapshot.context.tourDate = input.date;
    // 收敛：把下单/候补/补查所需的界面选择随查询一起冻结。网络线程分析后
    // 直接用这些值组装命令，不再回 GUI 读选座快照与车次号映射。
    input.seatChoices = selection.seatChoices;
    input.trainNoMap = selection.trainNoMap;
    input.requeryMidStation = requeryMidStation;

    // P1-2：只有真正进入 Grabbing 才按抓票语义分析/下单。
    // Pending 期间手动查询（含 F5）按普通余票查询处理，
    // 排队期绝不能因 canBooking>0 在预定时刻前下单。
    const bool candidateEnabled = grabbing && config.candidateSetting.isCandidate;
    const bool onlyCandidate = candidateEnabled && config.candidateSetting.onlyCandidate;
    input.grabMode = grabbing;
    input.wantTicket = grabbing && !onlyCandidate;
    // 候补一旦兑现就不再进入候补分析：后续查询结果若继续产出候选，会重新
    // candidateEntry 下第二笔候补单。购票路径（wantTicket）不受影响。
    input.wantCandidate = core::analysis::wantCandidateAnalysis(candidateEnabled,
                                                                candidateSucceeded);
    input.candidateFirst = candidateEnabled && config.candidateSetting.prioCandidate;
    input.onlyCandidate = onlyCandidate;
    return input;
}

} // namespace app
