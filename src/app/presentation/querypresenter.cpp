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

void QueryPresenter::requestGrabStop()
{
    if (m_grabStopRequest) {
        m_grabStopRequest();
    }
}

void QueryPresenter::onTicketAnalysisReady(const core::analysis::TicketQueryAnalysis &analysis)
{
    // 分析已经在回包线程完成；这里只消费值对象做渲染与文案。
    // 下单/候补/补查命令已由网络线程的 buildFlowCommands() 直接执行，本类
    // 不再回读界面快照、也不再 post 命令回网络线程。
    // 代次唯一所有者是 QuerySessionController：本类只按控制器登记的当前代次
    // 做等值判定，不再自行自增（自增会与控制器失步，跳跃/乱序下误收旧包）。
    if (analysis.generation == 0
        || analysis.generation != m_analysisGeneration.value()) {
        return;
    }

    // 定时抢票提前首查的「尚未开售」事实：无可预订行且所有车次都没有提交 token
    // （12306 未放票时 secretStr 为空；已开售但售罄仍带 token，可走候补，不误判）。
    // 在 querySettled 发出前算好，供主窗口驱动一次 100ms 延后补查。
    bool hasSubmitSecret = false;
    for (const QStringList &train : analysis.result.trains) {
        if (core::hasSubmitSecret(core::TrainRowFields::fromList(train))) {
            hasSubmitSecret = true;
            break;
        }
    }
    m_lastAnalysisNotOnSale = analysis.availableTrain.isEmpty() && !hasSubmitSecret;

    const core::TicketQueryResult &result = analysis.result;
    const UserConfig &uc = (*m_config).getUserConfig();
    const QString staFromName = uc.staFromName;
    const QString staToName = uc.staToName;
    const QString tourDate = uc.tourDate;

    // 已经拿到票（订单成功）时，不渲染后续返回的查询结果。查询本身已经回来，
    // 仍要发出终态事实，否则界面会一直停在"查询中"直到看门狗误报超时（评审 H4）。
    //
    // 候补成功是否为终态取决于模式：只有"只候补不购票"（onlyCandidate）下，
    // 候补兑现就是全部目标；混合模式下候补成功只是先拿到一张，订单流程仍要
    // 继续抢购票，后续查询结果照常渲染、照常打日志。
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
    // #17：先做时间窗过滤（acceptNewTrain=false 时 filter 恒 false，整轮直接跳过），
    // 只对通过的车次构造 TrainChoice + 查存在性，避免每轮为所有可订车次做无用功。
    m_autoAddedThisRound.clear();
    if (analysis.grabMode && m_trainAutoAddFilter && m_trainExists && m_trainAutoAdder) {
        for (const QStringList &trainInfo : analysis.availableTrain) {
            const QString &startTime = trainInfo[ESTARTTIME];
            if (!m_trainAutoAddFilter(startTime)) {
                continue;
            }
            core::TrainChoice choice;
            choice.code = trainInfo[ESTATIONTRAINCODE];
            choice.from = staFromName;
            choice.to = staToName;
            choice.startTime = startTime;
            choice.arriveTime = trainInfo[EARRIVETIME];
            choice.duration = trainInfo[ESPENDTIME];
            choice.trainNo = trainInfo[ETRAINNO];
            const core::TrainIdentifyKey key = choice.label();
            // 同一回包里同一车次只增开一次；且已在可选列表里的跳过。
            if (m_autoAddedThisRound.contains(key) || m_trainExists(key)) {
                continue;
            }
            m_autoAddedThisRound.insert(key);
            m_trainAutoAdder(choice);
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
    // 这是界面控制动作（停抓票），不是下单命令，仍留在 GUI 线程。
    if (analysis.onlyCandidate &&
        m_orderFlow->candidateState() == core::orderflow::CandidateFlowSucceeded) {
        requestGrabStop();
    }

    // 文案翻译：按 outcome 里的事实拼日志，纯展示，不产生任何命令。
    const core::analysis::AnalysisOutcome &outcome = analysis.outcome;
    if (outcome.candidateFirst) {
        if (outcome.candidateAttempted) {
            for (const QString &message : app::candidateMessages(outcome.candidate)) {
                postLog(message);
            }
        }
        if (outcome.ticketAttempted) {
            for (const QString &message : app::analysisMessages(outcome.ticket)) {
                postLog(message);
            }
        }
    } else {
        if (outcome.ticketAttempted) {
            for (const QString &message : app::analysisMessages(outcome.ticket)) {
                postLog(message);
            }
        }
        if (outcome.candidateAttempted) {
            for (const QString &message : app::candidateMessages(outcome.candidate)) {
                postLog(message);
            }
        }
    }
}
