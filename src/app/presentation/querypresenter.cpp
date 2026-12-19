#include "app/presentation/querypresenter.h"

#include "app/state/selectionmodel.h"
#include "app/presentation/analysismessages.h"
#include "core/selection/analysis_batch.h"
#include "core/config/configdata.h"
#include "core/log/log_bus.h"
#include "core/domain/user_config.h"
#include "core/domain/candidate_info.h"
#include "core/domain/train_fields.h"
#include "core/domain/literals.h"
#include "core/domain/submit_draft.h"
#include "core/domain/train_description.h"
#include "core/protocol/train_row_fields.h"
#include "core/protocol/traininfoparser.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iorderflowservice.h"

#include <QPair>

#include <utility>

using namespace app;

QueryPresenter::QueryPresenter(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, const ConfigData *config, SelectionModel *selection,
                               core::LogBus *log, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_query(query)
    , m_orderFlow(orderFlow)
    , m_config(config)
    , m_selection(selection)
    , m_log(log)
{
}

void QueryPresenter::postLog(const QString &message) const
{
    if (m_log) {
        m_log->post(message);
    }
}

void QueryPresenter::setGrabStopRequest(GrabStopRequest request)
{
    m_grabStopRequest = std::move(request);
}

void QueryPresenter::setAnalysisGeneration(quint64 generation)
{
    // 界面发起查询时登记；更早发出的回包即使晚到也不会触发动作。
    m_analysisGeneration.set(generation);
}

void QueryPresenter::setTrainAutoAddFilter(TrainAutoAddFilter filter)
{
    m_trainAutoAddFilter = std::move(filter);
}

void QueryPresenter::setTrainExistsChecker(TrainExistsChecker checker)
{
    m_trainExists = std::move(checker);
}

void QueryPresenter::setTrainAutoAdder(TrainAutoAdder adder)
{
    m_trainAutoAdder = std::move(adder);
}

void QueryPresenter::setSeatChoiceReader(SeatChoiceReader reader)
{
    m_seatChoiceReader = std::move(reader);
}

void QueryPresenter::setTrainNoMapReader(TrainNoMapReader reader)
{
    m_trainNoMapReader = std::move(reader);
}

void QueryPresenter::setRequeryMidStation(bool requery)
{
    m_requeryMidStation = requery;
}

void QueryPresenter::requestGrabStop()
{
    if (m_grabStopRequest) {
        m_grabStopRequest();
    }
}

void QueryPresenter::onTicketAnalysisReady(const core::analysis::TicketQueryAnalysis &analysis)
{
    // 分析已经在回包线程完成；这里只消费值对象，不再投递分析命令。
    if (analysis.generation < m_analysisGeneration.value()) {
        return;
    }
    m_analysisGeneration.set(analysis.generation + 1);

    const core::TicketQueryResult &result = analysis.result;
    const UserConfig &uc = (*m_config).getUserConfig();
    const QString staFromName = uc.staFromName;
    const QString staToName = uc.staToName;
    const QString tourDate = uc.tourDate;
    const core::StationCodeMap &stationMap = result.stationMap;

    // 已经拿到票（订单成功）时，不处理后续返回的查询结果。查询本身已经回来，
    // 仍要发出终态事实，否则界面会一直停在"查询中"直到看门狗误报超时（评审 H4）。
    //
    // 候补成功是否为终态取决于模式：只有"只候补不购票"（onlyCandidate）下，
    // 候补兑现就是全部目标；混合模式下候补成功只是先拿到一张，订单流程仍要
    // 继续抢购票，后续查询结果必须照常下单、照常打日志。若在这里一并按
    // 终态拦截，混合模式成功后就变成"既不下单、也无日志"的空转刷票。
    const bool candidateIsTerminal =
        analysis.onlyCandidate &&
        m_orderFlow->candidateState() == core::orderflow::CandidateFlowSucceeded;
    if (m_orderFlow->orderState() == core::orderflow::OrderFlowSucceeded ||
        candidateIsTerminal) {
        emit querySettled();
        return;
    }
    if (analysis.isEmpty()) {
        postLog(_("%1->%2(%3) 共查询到 0 趟车次, 可预订 0 趟车次")
                            .arg(staFromName, staToName, tourDate));
        emit clearRowsRequested();
        // 零结果是完全正常的终态：同样要清忙态/停看门狗。
        emit querySettled();
        return;
    }

    // 增开列车自动加入：回包已经筛好可预订行，界面只做控件意图，不再重复筛一遍。
    if (analysis.grabMode && m_trainAutoAddFilter && m_trainExists && m_trainAutoAdder) {
        for (const QStringList &trainInfo : analysis.availableTrain) {
            core::TrainChoice choice;
            choice.code = trainInfo[ESTATIONTRAINCODE];
            choice.from = staFromName;
            choice.to = staToName;
            choice.startTime = trainInfo[ESTARTTIME];
            choice.arriveTime = trainInfo[EARRIVETIME];
            choice.duration = trainInfo[ESPENDTIME];
            choice.trainNo = trainInfo[ETRAINNO];
            if (!m_trainExists(choice.label()) &&
                m_trainAutoAddFilter(trainInfo[ESTARTTIME])) {
                m_trainAutoAdder(choice);
            }
        }
    }

    if (analysis.grabMode) {
        postLog(_("%1->%2(%3) 共查询到 %4 趟车次, 可预订 %5 趟车次")
                            .arg(staFromName, staToName, tourDate)
                            .arg(result.trains.size())
                            .arg(analysis.availableTrain.size()));
    }

    // 分析与渲染解耦：结果已经算完，先把表画出来。
    emit rowsReady(result);
    // 终态事实与渲染分离：主窗口在唯一的 querySettled 处理器里清忙态。
    emit querySettled();

    // 仅候补且本轮候补已完成：只表达「该停了」的意图，停止动作由注入回调执行。
    if (analysis.onlyCandidate &&
        m_orderFlow->candidateState() == core::orderflow::CandidateFlowSucceeded) {
        requestGrabStop();
    }

    const core::analysis::AnalysisOutcome &outcome = analysis.outcome;
    const QVector<QStringList> &availableTrain = analysis.availableTrain;

    const auto applyCandidate = [&]() {
        if (!outcome.candidateAttempted) {
            return;
        }
        for (const QString &message : app::candidateMessages(outcome.candidate)) {
            postLog(message);
        }
        // 发现的席别是分析事实，分析结束后由调用方统一投递一次。
        if (!outcome.candidate.discoveredSeatTypes.isEmpty()) {
            const QVector<QChar> codes = outcome.candidate.discoveredSeatTypes;
            m_executor->post([orderFlow = m_orderFlow, codes]() {
                for (QChar code : codes) {
                    orderFlow->addCandidateSeatType(code);
                }
            });
        }
        if (outcome.candidate.hasCandidate) {
            m_executor->post([orderFlow = m_orderFlow,
                              info = outcome.candidate.candidateInfo]() {
                orderFlow->candidateEntry(info);
            });
        }
    };

    const auto applyTicket = [&]() {
        if (!outcome.ticketAttempted) {
            return;
        }
        const core::analysis::AnalysisResult &analysisResult = outcome.ticket;
        for (const QString &message : app::analysisMessages(analysisResult)) {
            postLog(message);
        }
        const int trainNoIdx =
            analysisResult.hasSelectedTrain() ? analysisResult.train.index : -1;
        if (trainNoIdx >= 0 && trainNoIdx < availableTrain.size()) {
            const core::analysis::SubmitInfo &submit = analysisResult.submit;
            if (!submit.submitTicketInfo.isEmpty() && !submit.oldPassengerTicketInfo.isEmpty()) {
                const QStringList &row = availableTrain[trainNoIdx];
                SubmitTicketDraft draft;
                draft.trainCode = row[ESTATIONTRAINCODE];
                draft.trainNo = row[ETRAINNO];
                draft.secretStr = row[ESECRETSTR];
                draft.ypDetailInfo = row[EYPINFO];
                draft.date = tourDate;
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
                const QChar seatType =
                    submit.seatTypes.isEmpty() ? QChar() : submit.seatTypes.first().second;
                // 座位/床铺必须在界面线程读成值，再整体投递到网络线程。
                const app::SeatChoice choice = m_seatChoiceReader
                                                    ? m_seatChoiceReader(seatType)
                                                    : app::SeatChoice();
                const QString seats = submit.seatTypes.isEmpty() ? QString() : choice.seats;
                const int bedLow = choice.bedLow;
                const int bedMiddle = choice.bedMiddle;
                const int bedHigh = choice.bedHigh;
                // 「填草稿 → 存选座 → 启动下单」原来分三个 lambda 投递，中间会被
                // 1-3 秒后的下一份查询回包插进来覆盖草稿、二次启动流程并卡死状态机。
                // 现在合成一条命令：在网络线程一次完成 busy 检查与快照冻结。
                m_executor->post([orderFlow = m_orderFlow, draft, seatType, seats,
                                  bedLow, bedMiddle, bedHigh]() {
                    orderFlow->submitFromQuery(draft, seatType, seats,
                                               bedLow, bedMiddle, bedHigh);
                });
            } else {
                postLog(_("生成车票提交信息失败"));
            }
        } else if ((*m_config).grabSetting.queryMidStation && m_requeryMidStation) {
            m_requeryMidStation = false;
            // 经停查询的状态与定时器都在网络线程，先把界面上的参数取成值再投递，
            // 避免在界面线程直接调用 MidTrainQuery（定时器跨线程启动会失败）。
            const QList<core::TrainIdentifyKey> selectedTrainList = m_selection->trainList();
            const QMap<QString, QString> trainNoMap = m_trainNoMapReader
                                                          ? m_trainNoMapReader()
                                                          : QMap<QString, QString>();
            const QList<QString> selectedSeatType = m_selection->seatTypes();
            const int passengerCount = static_cast<int>(m_selection->passengers().size());
            m_executor->post([query = m_query, selectedTrainList, trainNoMap,
                              selectedSeatType, passengerCount]() {
                query->restartMidStationQuery(selectedTrainList, trainNoMap,
                                              selectedSeatType, passengerCount);
            });
        }
    };

    // 日志顺序与原来的先后策略一致：候补优先时先说候补，否则先说选车。
    if (outcome.candidateFirst) {
        applyCandidate();
        applyTicket();
    } else {
        applyTicket();
        applyCandidate();
    }
}
