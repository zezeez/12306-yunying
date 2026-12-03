#include "app/presentation/querypresenter.h"

#include "app/state/selectionmodel.h"
#include "core/selection/analysis.h"
#include "core/config/configdata.h"
#include "core/domain/user_config.h"
#include "core/domain/candidate_info.h"
#include "core/domain/train_fields.h"
#include "core/domain/literals.h"
#include "core/domain/submit_draft.h"
#include "core/domain/train_description.h"
#include "core/protocol/traininfoparser.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iorderflowservice.h"

#include <QPair>

#include <utility>

using namespace app;

QueryPresenter::QueryPresenter(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, ConfigData *config, SelectionModel *selection,
                               QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_query(query)
    , m_orderFlow(orderFlow)
    , m_config(config)
    , m_selection(selection)
{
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
        emit logMessage(_("%1->%2(%3) 共查询到 0 趟车次, 可预订 0 趟车次")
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
        // 增开列车的标签必须和表格/下拉列表里的写法一致，否则 hasTrain()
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
                    const QString trainDesc = core::trainLabelWithTime(
                        trainInfo[ESTATIONTRAINCODE], fromStationName, toStationName,
                        trainInfo[ESTARTTIME], trainInfo[EARRIVETIME], trainInfo[ESPENDTIME]);
                    if (!m_trainExists(trainDesc) &&
                        m_trainAutoAddFilter(trainInfo[ESTARTTIME])) {
                        // 选了接受增开列车：只描述意图，控件操作由 SelectionPanel 完成。
                        m_trainAutoAdder(trainDesc, trainInfo[ETRAINNO],
                                         core::trainLabel(trainInfo[ESTATIONTRAINCODE],
                                                          fromStationName, toStationName));
                    }
                }
                canBooking++;
            }
            if ((*m_config).candidateSetting.isCandidate) {
                candidateTrain.push_back(trainInfo);
            }
        }

        emit logMessage(_("%1->%2(%3) 共查询到 %4 趟车次, 可预订 %5 趟车次")
                            .arg(staFromName, staToName, tourDate)
                            .arg(allTrain.size())
                            .arg(canBooking));

        Analysis candidateAnalysis(candidateTrain, m_contextBuilder ? m_contextBuilder() : core::SelectionContext());
        const QList<QString> &candidateSeatTypes = m_selection->seatTypes();
        const QSet<QString> &selectedTrains = m_selection->trainSet();
        auto mayCandidate = [&](Analysis &analysis) {
            QStringList messages;
            CandidateDateInfo candidateInfo;
            const bool result = analysis.mayCandidate(stationMap, (*m_config).getUserConfig().tourDate,
                                                      candidateSeatTypes, selectedTrains, messages,
                                                      &candidateInfo);
            for (const QString &message : messages) {
                emit logMessage(message);
            }
            if (result) {
                m_executor->post([orderFlow = m_orderFlow, candidateInfo]() { orderFlow->candidateEntry(candidateInfo); });
            }
            return result;
        };

        int trainNoIdx = -1;
        bool hasCandidate = false;
        if ((*m_config).candidateSetting.isCandidate && (*m_config).candidateSetting.onlyCandidate) {
            if (m_orderFlow->candidateState() == core::orderflow::CandidateFlowSucceeded) {
                // 结束任务
                requestGrabStop();
            }
            mayCandidate(candidateAnalysis);
        } else {
            if ((*m_config).candidateSetting.isCandidate && (*m_config).candidateSetting.prioCandidate) {
                hasCandidate = mayCandidate(candidateAnalysis);
            }

            if (canBooking && !hasCandidate) {
                Analysis ana(availableTrain, m_contextBuilder ? m_contextBuilder() : core::SelectionContext());
                std::pair<QString, QString> ticketStr;
                QVector<QPair<QString, QChar>> submitSeatType;
                trainNoIdx = ana.analysisTrain(ticketStr, submitSeatType, stationMap);
                if (trainNoIdx != -1) {
                    if (!ticketStr.first.isEmpty() && !ticketStr.second.isEmpty()) {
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
                        draft.submitSeatType = submitSeatType;
                        draft.passengerTicketInfo = ticketStr.first;
                        draft.oldPassengerTicketInfo = ticketStr.second;
                        draft.bedLevelInfo = row[EBEDLEVELINFO];
                        draft.seatDiscountInfo = row[ESEATDISCOUNTINFO];
                        const QChar seatType = submitSeatType.isEmpty() ? QChar() : submitSeatType.first().second;
                        // 座位/床铺必须在界面线程读成值，再整体投递到网络线程。
                        const app::SeatChoice choice = m_seatChoiceReader
                                                            ? m_seatChoiceReader(seatType)
                                                            : app::SeatChoice();
                        const QString seats = submitSeatType.isEmpty() ? QString() : choice.seats;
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
                        emit logMessage(_("生成车票提交信息失败"));
                    }
                } else if ((*m_config).grabSetting.queryMidStation && m_requeryMidStation) {
                    m_requeryMidStation = false;
                    // 经停查询的状态与定时器都在网络线程，先把界面上的参数取成值再投递，
                    // 避免在界面线程直接调用 MidTrainQuery（定时器跨线程启动会失败）。
                    const QList<QString> selectedTrainList = m_selection->trainList();
                    const QMap<QString, QString> trainNoMap = m_trainNoMapReader
                                                                  ? m_trainNoMapReader()
                                                                  : QMap<QString, QString>();
                    const QList<QString> selectedSeatType = m_selection->seatTypes();
                    const int passengerCount = m_selection->passengers().size();
                    m_executor->post([query = m_query, selectedTrainList, trainNoMap, selectedSeatType, passengerCount]() {
                        query->restartMidStationQuery(selectedTrainList, trainNoMap,
                                                   selectedSeatType, passengerCount);
                    });
                }
            }
            if ((*m_config).candidateSetting.isCandidate &&
                !(*m_config).candidateSetting.prioCandidate &&
                trainNoIdx == -1) {
                mayCandidate(candidateAnalysis);
            }
        }
    }

    emit rowsReady(result);
}
