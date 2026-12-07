#include "core/selection/analysis_batch.h"

#include "core/selection/analysis.h"

namespace core {
namespace analysis {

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
