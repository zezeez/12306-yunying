#include "core/selection/analysis_batch.h"

#include "core/domain/literals.h"
#include "core/domain/train_fields.h"
#include "core/protocol/train_row_fields.h"
#include "core/selection/analysis.h"

namespace core {
namespace analysis {

TicketRows selectTicketRows(const core::TicketQueryResult &result, bool wantCandidate)
{
    TicketRows rows;
    for (const QStringList &train : result.trains) {
        // 可订性由 core 唯一谓词决定：展示层标"不可订"的运行图调整车次，
        // 分析阶段也不得进入提交串或候补串。
        if (!hasSubmitSecret(core::TrainRowFields::fromList(train))) {
            continue;
        }
        if (isBookableTrainRow(train)) {
            rows.available.push_back(train);
            ++rows.canBooking;
        }
        if (wantCandidate && isCandidateEligibleTrainRow(train)) {
            rows.candidate.push_back(train);
        }
    }
    return rows;
}

AnalysisOutcome analyzeBatch(const AnalysisRequest &request)
{
    AnalysisOutcome outcome;
    outcome.generation = request.generation;
    outcome.candidateFirst = request.candidateFirst;

    auto runTicket = [&]() {
        outcome.ticket = analyze(request.ticketSnapshot);
        outcome.ticketAttempted = true;
    };
    auto runCandidate = [&]() {
        outcome.candidate = analyzeCandidate(request.candidateSnapshot, request.date,
                                             request.seatTypes, request.trains);
        outcome.candidateAttempted = true;
    };

    if (request.candidateFirst) {
        // 候补优先：命中候选就不必再跑选车。
        if (request.wantCandidate) {
            runCandidate();
        }
        if (request.wantTicket && (!outcome.candidateAttempted || !outcome.candidate.hasCandidate)) {
            runTicket();
        }
    } else {
        // 选车优先：选到了就不必再跑候补。
        if (request.wantTicket) {
            runTicket();
        }
        if (request.wantCandidate && (!outcome.ticketAttempted || !outcome.ticket.hasSelectedTrain())) {
            runCandidate();
        }
    }
    return outcome;
}

} // namespace analysis
} // namespace core
