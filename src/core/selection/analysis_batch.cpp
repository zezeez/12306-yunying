#include "core/selection/analysis_batch.h"

#include "core/domain/literals.h"
#include "core/domain/train_fields.h"
#include "core/selection/analysis.h"

namespace core {
namespace analysis {

TicketRows selectTicketRows(const core::TicketQueryResult &result, bool wantCandidate)
{
    TicketRows rows;
    for (const QStringList &train : result.trains) {
        // 没有 secretStr 的行既不能下单也不能候补，原界面筛选也是先把它剔掉。
        if (train.size() <= ESECRETSTR || train[ESECRETSTR].isEmpty()) {
            continue;
        }
        if (train.size() > ECANWEBBUY && train[ECANWEBBUY] == _("Y")) {
            rows.available.push_back(train);
            ++rows.canBooking;
        }
        if (wantCandidate) {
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
