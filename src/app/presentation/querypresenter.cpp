#include "app/presentation/querypresenter.h"

#include "app/state/selectionmodel.h"
#include "app/presentation/analysismessages.h"
#include "core/selection/analysis.h"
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
#include <QPointer>

#include <utility>

using namespace app;

QueryPresenter::QueryPresenter(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, ConfigData *config, SelectionModel *selection,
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

void QueryPresenter::setGrabStateChecker(GrabStateChecker checker)
{
    m_grabStateChecker = std::move(checker);
}

void QueryPresenter::setGrabStopRequest(GrabStopRequest request)
{
    m_grabStopRequest = std::move(request);
}

void QueryPresenter::setContextBuilder(ContextBuilder builder)
{
    m_contextBuilder = std::move(builder);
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

bool QueryPresenter::isGrabbing() const
{
    return m_grabStateChecker ? m_grabStateChecker() : false;
}

void QueryPresenter::requestGrabStop()
{
    if (m_grabStopRequest) {
        m_grabStopRequest();
    }
}

void QueryPresenter::onTicketData(const core::TicketQueryResult &result)
{
    // 每一份查询回包都开一代：包括提前返回的空结果，这样在途的旧分析
    // 不会在表格已清空后仍投递下单动作。
    const quint64 generation = ++m_analysisGeneration;
    const UserConfig &uc = (*m_config).getUserConfig();
    const QString staFromName = uc.staFromName;
    const QString staToName = uc.staToName;
    const QString tourDate = uc.tourDate;
    const core::StationCodeMap &stationMap = result.stationMap;

    // 已经下单成功了，不处理后续返回的查询结果
    if (m_orderFlow->orderState() == core::orderflow::OrderFlowSucceeded ||
        m_orderFlow->candidateState() == core::orderflow::CandidateFlowSucceeded) {
        return;
    }
    const QVector<QStringList> &resultList = result.trains;
    if (stationMap.isEmpty() || resultList.isEmpty()) {
        postLog(_("%1->%2(%3) 共查询到 0 趟车次, 可预订 0 趟车次")
                            .arg(staFromName, staToName, tourDate));
        emit clearRowsRequested();
        return;
    }

    QVector<QStringList> allTrain = resultList;

    // 抢票模式先分析车票再渲染，防止渲染浪费时间
    if (isGrabbing()) {
        int canBooking = 0;
        QVector<QStringList> availableTrain;
        QVector<QStringList> candidateTrain;
        // 增开列车的选择键必须和表格/下拉列表里的写法一致，否则"是否已存在"
        // 永远落空，同一趟车会被重复加入。站名取当前查询条件。
        const QString fromStationName = uc.staFromName;
        const QString toStationName = uc.staToName;

        for (QStringList &trainInfo : allTrain) {
            if (trainInfo[ESECRETSTR].isEmpty()) {
                continue;
            }

            if (trainInfo[ECANWEBBUY] == _("Y")) {
                availableTrain.push_back(trainInfo);
                if (m_trainAutoAddFilter && m_trainExists && m_trainAutoAdder) {
                    // 增开列车的标识必须和表格/下拉列表里的写法一致，
                    // 否则同一趟车会被重复加入。键与展示文本都由 core 生成，
                    // 这里不再自己拼车次串。
                    core::TrainChoice choice;
                    choice.code = trainInfo[ESTATIONTRAINCODE];
                    choice.from = fromStationName;
                    choice.to = toStationName;
                    choice.startTime = trainInfo[ESTARTTIME];
                    choice.arriveTime = trainInfo[EARRIVETIME];
                    choice.duration = trainInfo[ESPENDTIME];
                    choice.trainNo = trainInfo[ETRAINNO];
                    if (!m_trainExists(choice.label()) &&
                        m_trainAutoAddFilter(trainInfo[ESTARTTIME])) {
                        // 选了接受增开列车：只描述意图，控件操作由 SelectionPanel 完成。
                        m_trainAutoAdder(choice);
                    }
                }
                canBooking++;
            }
            if ((*m_config).candidateSetting.isCandidate) {
                candidateTrain.push_back(trainInfo);
            }
        }

        postLog(_("%1->%2(%3) 共查询到 %4 趟车次, 可预订 %5 趟车次")
                            .arg(staFromName, staToName, tourDate)
                            .arg(allTrain.size())
                            .arg(canBooking));

        // 界面线程只做一件事：把选择模型、配置与车次行读成值快照。
        // 分析作为一条命令投递到网络线程，结果以 AnalysisOutcome 值对象回到界面。
        const core::SelectionContext selectionContext =
            m_contextBuilder ? m_contextBuilder() : core::SelectionContext();

        core::analysis::AnalysisRequest request;
        request.generation = generation;
        request.date = tourDate;
        request.seatTypes = m_selection->seatTypes();
        request.trains = m_selection->trainSet();
        request.candidateSnapshot.trains = core::trainRowsFromLists(candidateTrain);
        request.candidateSnapshot.context = selectionContext;
        request.candidateSnapshot.stationMap = stationMap;
        request.ticketSnapshot.trains = core::trainRowsFromLists(availableTrain);
        request.ticketSnapshot.context = selectionContext;
        request.ticketSnapshot.stationMap = stationMap;

        const bool candidateEnabled = (*m_config).candidateSetting.isCandidate;
        const bool onlyCandidate = candidateEnabled && (*m_config).candidateSetting.onlyCandidate;
        const bool prioCandidate = candidateEnabled && (*m_config).candidateSetting.prioCandidate;
        request.wantCandidate = candidateEnabled;
        request.wantTicket = canBooking > 0 && !onlyCandidate;
        request.candidateFirst = prioCandidate;
        if (onlyCandidate &&
            m_orderFlow->candidateState() == core::orderflow::CandidateFlowSucceeded) {
            requestGrabStop();
        }

        // QPointer 让网络线程的命令在 presenter 已析构时安全退出；
        // 回到界面线程用 QueuedConnection，结果仍是那一份值对象。
        QPointer<QueryPresenter> weak(this);
        m_executor->post([weak, request, result, availableTrain]() {
            const core::analysis::AnalysisOutcome outcome = core::analysis::analyzeBatch(request);
            if (!weak) {
                return;
            }
            QMetaObject::invokeMethod(
                weak.data(),
                [weak, generation = request.generation, outcome, result, availableTrain]() {
                    if (weak) {
                        weak->onAnalysisOutcome(generation, outcome, result, availableTrain);
                    }
                },
                Qt::QueuedConnection);
        });
    }

    // 分析已经离开界面线程：渲染不必等它，先出表。
    emit rowsReady(result);
}

void QueryPresenter::onAnalysisOutcome(quint64 generation,
                                       const core::analysis::AnalysisOutcome &outcome,
                                       const core::TicketQueryResult &result,
                                       const QVector<QStringList> &availableTrain)
{
    // 抢票每秒一轮：迟到的分析必须丢弃，否则旧结果会覆盖新一轮的动作。
    if (generation != m_analysisGeneration) {
        return;
    }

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
                const core::StationCodeMap &stationMap = result.stationMap;
                const QString tourDate = (*m_config).getUserConfig().tourDate;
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
