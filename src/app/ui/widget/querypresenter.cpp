#include "app/ui/widget/querypresenter.h"

#include "app/ui/selectionmodel.h"
#include "app/ui/dialog/seatdialog.h"
#include "app/ui/dialog/trainnodialog.h"
#include "core/analysis/analysis.h"
#include "core/data/configdata.h"
#include "core/domain/data_types.h"
#include "core/domain/train_fields.h"
#include "core/domain/literals.h"
#include "core/domain/submit_draft.h"
#include "core/domain/train_description.h"
#include "core/protocol/traininfoparser.h"
#include "net/nethelper.h"
#include "net/orderflow/orderflowimpl.h"

#include <QPair>

#include <utility>

using namespace app;

QueryPresenter::QueryPresenter(NetHelper *net, ConfigData *config, SelectionModel *selection,
                               TrainNoDialog *trainNoDialog, SeatDialog *seatDialog, QObject *parent)
    : QObject(parent), m_net(net), m_config(config), m_selection(selection),
      m_trainNoDialog(trainNoDialog), m_seatDialog(seatDialog) {}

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

void QueryPresenter::onTicketData(const QVariantMap &data)
{
    UserConfig &uc = (*m_config).getUserConfig();
    const QString staFromName = uc.staFromName;
    const QString staToName = uc.staToName;
    const QString tourDate = uc.tourDate;
    const QVariantMap stationMap = data[_("map")].toMap();

    // 已经下单成功了，不处理后续返回的查询结果
    if (m_net->orderFlowService()->orderState() == OrderFlowSucceeded ||
        m_net->orderFlowService()->candidateState() == CandidateFlowSucceeded) {
        return;
    }
    const QVariantList resultList = data[_("result")].toList();
    if (stationMap.isEmpty() || resultList.isEmpty()) {
        emit logMessage(_("%1->%2(%3) 共查询到 0 趟车次, 可预订 0 趟车次")
                            .arg(staFromName, staToName, tourDate));
        emit clearRowsRequested();
        return;
    }

    TrainInfoParseOptions parseOptions;
    parseOptions.minimumFields = ETRAININFOMAX;
    parseOptions.requireTrainCode = true;
    QVector<QStringList> allTrain = TrainInfoParser::parseList(resultList, parseOptions);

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
                if (m_trainAutoAddFilter && m_trainNoDialog) {
                    const QString trainDesc = core::trainLabelWithTime(
                        trainInfo[ESTATIONTRAINCODE], fromStationName, toStationName,
                        trainInfo[ESTARTTIME], trainInfo[EARRIVETIME], trainInfo[ESPENDTIME]);
                    if (!m_trainNoDialog->hasTrain(trainDesc) &&
                        m_trainAutoAddFilter(trainInfo[ESTARTTIME])) {
                        // 选了接受增开列车，自动加到已选列表
                        m_trainNoDialog->addTrain(trainDesc, trainInfo[ETRAINNO]);
                        m_trainNoDialog->addSelectedTrain(core::trainLabel(
                            trainInfo[ESTATIONTRAINCODE], fromStationName, toStationName));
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
                NetHelper *net = m_net;
                net->post([net, candidateInfo]() { net->orderFlowService()->candidateEntry(candidateInfo); });
            }
            return result;
        };

        int trainNoIdx = -1;
        bool hasCandidate = false;
        if ((*m_config).candidateSetting.isCandidate && (*m_config).candidateSetting.onlyCandidate) {
            if (m_net->orderFlowService()->candidateState() == CandidateFlowSucceeded) {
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
                        draft.startSTationName = stationMap.value(row[ESTARTSTATIONTELECODE]).toString();
                        draft.endStationName = stationMap.value(row[EENDSTATIONTELECODE]).toString();
                        draft.fromStationCode = row[EFROMSTATIONTELECODE];
                        draft.fromStationName = stationMap.value(row[EFROMSTATIONTELECODE]).toString();
                        draft.toStationCode = row[ETOSTATIONTELECODE];
                        draft.toStationName = stationMap.value(row[ETOSTATIONTELECODE]).toString();
                        draft.fromTime = row[ESTARTTIME];
                        draft.toTime = row[EARRIVETIME];
                        draft.travelTime = row[ESPENDTIME];
                        draft.submitSeatType = submitSeatType;
                        draft.passengerTicketInfo = ticketStr.first;
                        draft.oldPassengerTicketInfo = ticketStr.second;
                        draft.bedLevelInfo = row[EBEDLEVELINFO];
                        draft.seatDiscountInfo = row[ESEATDISCOUNTINFO];
                        NetHelper *net = m_net;
                        net->post([net, draft]() { net->orderFlowService()->prepareSubmit(draft); });

                        const QChar seatType = submitSeatType.isEmpty() ? QChar() : submitSeatType.first().second;
                        const QString seats = submitSeatType.isEmpty()
                                                  ? QString()
                                                  : m_seatDialog->getChoosedSeats(seatType);
                        NetHelper *network = m_net;
                        // 床铺选择必须在界面线程读出来，再整体投递到网络线程。
                        const int bedLow = m_seatDialog->getChoosedBeds(BEDLOW);
                        const int bedMiddle = m_seatDialog->getChoosedBeds(BEDMIDDLE);
                        const int bedHigh = m_seatDialog->getChoosedBeds(BEDHIGH);
                        network->post([network, seatType, seats, bedLow, bedMiddle, bedHigh]() {
                            network->orderFlowService()->setSeatSelectionSnapshot(seatType, seats, bedLow,
                                                                                  bedMiddle, bedHigh);
                        });
                        // 提交订单入口
                        network->post([network]() { network->orderFlowService()->checkUser(); });
                    } else {
                        emit logMessage(_("生成车票提交信息失败"));
                    }
                } else if ((*m_config).grabSetting.queryMidStation && m_requeryMidStation) {
                    m_requeryMidStation = false;
                    NetHelper *nh = m_net;
                    // 经停查询的状态与定时器都在网络线程，先把界面上的参数取成值再投递，
                    // 避免在界面线程直接调用 MidTrainQuery（定时器跨线程启动会失败）。
                    const QList<QString> selectedTrainList = m_selection->trainList();
                    const QMap<QString, QString> trainNoMap = m_trainNoDialog->getTrainNoMap();
                    const QList<QString> selectedSeatType = m_selection->seatTypes();
                    const int passengerCount = m_selection->passengers().size();
                    nh->post([nh, selectedTrainList, trainNoMap, selectedSeatType, passengerCount]() {
                        MidTrainQuery &midTrain = nh->midStationQuery();
                        if (!midTrain.isEmpty()) {
                            midTrain.clear();
                        }
                        midTrain.initTrain(selectedTrainList, trainNoMap, selectedSeatType,
                                           passengerCount);
                        midTrain.start();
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

    emit rowsReady(allTrain, stationMap);
}
