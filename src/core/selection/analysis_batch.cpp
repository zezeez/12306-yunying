#include "core/selection/analysis_batch.h"

#include "core/domain/literals.h"
#include "core/domain/train_fields.h"
#include "core/protocol/train_row_fields.h"
#include "core/selection/analysis.h"

#include <utility>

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

FlowCommands buildFlowCommands(const TicketQueryAnalysis &analysis,
                               const AnalysisRequest &request)
{
    FlowCommands commands;
    commands.generation = analysis.generation;
    commands.candidateFirst = analysis.outcome.candidateFirst;

    const AnalysisOutcome &outcome = analysis.outcome;
    const QVector<QStringList> &availableTrain = analysis.availableTrain;

    // 候补命令：发现的席别一次统一提交，命中候选则入队。
    if (outcome.candidateAttempted) {
        commands.candidateSeatTypes = outcome.candidate.discoveredSeatTypes;
        if (outcome.candidate.hasCandidate) {
            commands.hasCandidateEntry = true;
            commands.candidateEntry = outcome.candidate.candidateInfo;
        }
    }

    // 购票命令：从分析选中的车次行 + 冻结的选座快照组装草稿。
    // 全部输入来自 analysis 与 request 两个值对象，不读界面、不读全局。
    if (outcome.ticketAttempted) {
        const AnalysisResult &analysisResult = outcome.ticket;
        const int trainNoIdx =
            analysisResult.hasSelectedTrain() ? analysisResult.train.index : -1;
        if (trainNoIdx >= 0 && trainNoIdx < availableTrain.size()) {
            const SubmitInfo &submit = analysisResult.submit;
            if (outcome.ticket.ok() && !submit.submitTicketInfo.isEmpty() &&
                !submit.oldPassengerTicketInfo.isEmpty()) {
                const QStringList &row = availableTrain[trainNoIdx];
                SubmitTicketDraft &draft = commands.submitDraft;
                draft.trainCode = row[ESTATIONTRAINCODE];
                draft.trainNo = row[ETRAINNO];
                draft.secretStr = row[ESECRETSTR];
                draft.ypDetailInfo = row[EYPINFO];
                draft.date = request.date;
                const StationCodeMap &stationMap = analysis.result.stationMap;
                draft.startSTationName = stationMap.value(row[ESTARTSTATIONTELECODE]);
                draft.endStationName = stationMap.value(row[EENDSTATIONTELECODE]);
                draft.fromStationCode = row[EFROMSTATIONTELECODE];
                draft.fromStationName = stationMap.value(row[EFROMSTATIONTELECODE]);
                draft.toStationCode = row[ETOSTATIONTELECODE];
                draft.toStationName = stationMap.value(row[ETOSTATIONTELECODE]);
                draft.fromTime = row[ESTARTTIME];
                draft.toTime = row[EARRIVETIME];
                draft.travelTime = row[ESPENDTIME];
                draft.submitSeatType = submit.seatTypes;
                draft.passengerTicketInfo = submit.submitTicketInfo;
                draft.oldPassengerTicketInfo = submit.oldPassengerTicketInfo;
                draft.bedLevelInfo = row[EBEDLEVELINFO];
                draft.seatDiscountInfo = row[ESEATDISCOUNTINFO];

                // 选座快照按席别码从发起时冻结的 seatChoices 里取，不再回 GUI 读。
                commands.hasSubmit = true;
                commands.submitSeatType =
                    submit.seatTypes.isEmpty() ? QChar() : submit.seatTypes.first().second;
                const core::SeatChoice choice =
                    request.seatChoices.value(commands.submitSeatType, core::SeatChoice());
                commands.submitSeats = choice.seats;
                commands.submitBedLow = choice.bedLow;
                commands.submitBedMiddle = choice.bedMiddle;
                commands.submitBedHigh = choice.bedHigh;
            }
        }
    }

    // 无票时自动补查沿途车站：以抢票模式 + 购票开关 + 换条件标志为门控，
    // 不依赖 ticketAttempted（canBooking==0 时 wantTicket 为 false，永远进不了
    // 上面的分支）。只有本轮没有生成购票草稿时才补查，避免重复请求。
    if (!commands.hasSubmit && request.grabMode &&
        request.ticketSnapshot.context.grabSetting.queryMidStation &&
        request.requeryMidStation) {
        commands.hasMidStationRequery = true;
        commands.midSelectedTrains = request.ticketSnapshot.context.selectedTrainList;
        commands.midTrainNoMap = request.trainNoMap;
        commands.midSelectedSeatTypes = request.seatTypes;
        commands.midPassengerCount = request.ticketSnapshot.context.passengers.size();
    }

    return commands;
}

} // namespace analysis
} // namespace core
