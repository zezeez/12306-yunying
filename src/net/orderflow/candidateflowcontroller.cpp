#include "net/orderflow/candidateflowcontroller.h"

#include "core/config/appconfig.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/selection/analysis.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/query/queryprotocolstate.h"
#include "net/transport/httptransport.h"

#include <QDateTime>
#include <QDebug>

#include <algorithm>
#include "core/domain/seat_type_catalog.h"

using namespace core::orderflow;

CandidateFlowController::CandidateFlowController(HttpTransport &http, NetMetrics &metrics,
                                                 core::LogBus &log, SessionData &session,
                                                 net::QueryProtocolState &state, ILoginService &login,
                                                 IQueryService &query, IPayService &pay,
                                                 net::PresentationMessages messages)
    : FlowController(http, metrics, log, session, state, login, query, pay),
      m_strategy(QStringLiteral("候补"), this),
      m_messages(std::move(messages))
{
    // 状态读取器由状态机提供：策略对象只做比较与告警，调用点不再写死
    // isCandidateFlow(...) 这种硬编码守卫。
    m_strategy.setStateProvider([this]() { return static_cast<int>(m_flow.state()); });
    configureMachine();
}

CandidateFlowController::~CandidateFlowController()
{
    m_strategy.stopRetry();
    // 轮询与重试计时器由策略对象在析构时收口。
}

void CandidateFlowController::configureMachine()
{
    // 失败/取消清理挂在这里：进入终态时状态机调用一次，
    // 各 reply 处理函数只负责返回 Failed 事件。
    m_flow.setTerminalHandler(
        [this](core::orderflow::CandidateFlowState state, core::FailureCategory category) {
            onTerminal(state, category);
        });

    using core::orderflow::CandidateEvent;
    using core::orderflow::CandidateFlowState;

    auto onCandidate = [this](CandidateFlowState from, CandidateEvent event,
                              CandidateFlowState to,
                              const core::orderflow::CandidateFlow::Action &action) {
        if (!m_flow.setAction(from, event, to, action)) {
            logMessage(core::logLine() << "候补状态机动作注册失败"
                                      << static_cast<int>(from) << "-"
                                      << static_cast<int>(event) << "-> " << static_cast<int>(to));
        }
    };

    // 候补：四个入口状态用 Begin 进校验、用 Resume 直接进确认；
    // WaitingDiffDate 再开一轮用 Begin 回到校验（它是唯一既非入口也非终态、
    // 又能重新 Begin 的状态）。
    const CandidateFlowState candidateEntryStates[] = {
        CandidateFlowIdle, CandidateFlowSucceeded, CandidateFlowFailed,
        CandidateFlowCancelled
    };
    onCandidate(CandidateFlowWaitingDiffDate, CandidateEvent::Begin, CandidateFlowCheckingFace,
                [this](core::orderflow::CandidateContext &) { return chechFace(); });
    for (CandidateFlowState state : candidateEntryStates) {
        onCandidate(state, CandidateEvent::Begin, CandidateFlowCheckingFace,
                    [this](core::orderflow::CandidateContext &) { return chechFace(); });
        onCandidate(state, CandidateEvent::Resume, CandidateFlowConfirming,
                    [this](core::orderflow::CandidateContext &) { return confirmHB(); });
    }
    onCandidate(CandidateFlowCheckingFace, CandidateEvent::Succeeded, CandidateFlowSubmitting,
                [this](core::orderflow::CandidateContext &) { return submitCandidateOrderRequest(); });
    onCandidate(CandidateFlowCheckingFace, CandidateEvent::ExistingOrder, CandidateFlowSucceeded,
                [this](core::orderflow::CandidateContext &) { return completeExistingCandidateSuccess(); });
    onCandidate(CandidateFlowSubmitting, CandidateEvent::Succeeded,
                CandidateFlowInitializingPassengers,
                [this](core::orderflow::CandidateContext &) { return passengerInitApi(); });
    onCandidate(CandidateFlowInitializingPassengers, CandidateEvent::Succeeded,
                CandidateFlowCheckingQueue,
                [this](core::orderflow::CandidateContext &) { return getCandidateQueueNum(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateEvent::Succeeded, CandidateFlowConfirming,
                [this](core::orderflow::CandidateContext &) { return confirmHB(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateEvent::DiffDateRequired,
                CandidateFlowWaitingDiffDate,
                [this](core::orderflow::CandidateContext &) { return startCandidateDiffDateQueries(); });
    onCandidate(CandidateFlowWaitingDiffDate, CandidateEvent::Succeeded, CandidateFlowConfirming,
                [this](core::orderflow::CandidateContext &) { return confirmHB(); });
    onCandidate(CandidateFlowConfirming, CandidateEvent::Succeeded, CandidateFlowWaitingQueue,
                [this](core::orderflow::CandidateContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateEvent::Retry, CandidateFlowWaitingQueue,
                [this](core::orderflow::CandidateContext &) { return requestCandidateQueue(); });
    onCandidate(CandidateFlowWaitingQueue, CandidateEvent::Completed, CandidateFlowSucceeded,
                [this](core::orderflow::CandidateContext &) { return completeCandidateSuccess(); });

    // 候补的瞬时失败自环：WaitingQueue 的 Retry 已有排队轮询动作，这里补上其余
    // 只读步骤；Submitting/Confirming/WaitingDiffDate 保持不可重试。
    onCandidate(CandidateFlowCheckingFace, CandidateEvent::Retry, CandidateFlowCheckingFace,
                [this](core::orderflow::CandidateContext &) { return chechFace(); });
    onCandidate(CandidateFlowInitializingPassengers, CandidateEvent::Retry,
                CandidateFlowInitializingPassengers,
                [this](core::orderflow::CandidateContext &) { return passengerInitApi(); });
    onCandidate(CandidateFlowCheckingQueue, CandidateEvent::Retry, CandidateFlowCheckingQueue,
                [this](core::orderflow::CandidateContext &) { return getCandidateQueueNum(); });
}

void CandidateFlowController::setPassengerNames(const QStringList &passengerNames)
{
    // 流程在跑时拒绝改写：选择已经在 Begin/Resume 时冻结进上下文，
    // 中途换人会让本轮候补用新乘客配旧席别/旧车次。
    if (isActive()) {
        logMessage(_("候补流程进行中，忽略本次乘车人变更"));
        return;
    }
    m_pendingSelection.passengerNames = passengerNames;
}

void CandidateFlowController::setCandidateSelection(const QList<QString> &candidateSeatTypes,
                                                    const QSet<core::TrainIdentifyKey> &candidateTrains)
{
    if (isActive()) {
        logMessage(_("候补流程进行中，忽略本次候补选择变更"));
        return;
    }
    m_pendingSelection.candidateSeatTypes = candidateSeatTypes;
    m_pendingSelection.candidateTrains = candidateTrains;
}

void CandidateFlowController::stopAndReset()
{
    m_strategy.stopPollTimer();
    m_strategy.stopRetry();
    // 取消只把活动状态带到 Cancelled，终态（Succeeded/Failed）不会自己回 Idle，
    // 所以停止任务后统一复位，下一轮抢票从干净状态开始。
    m_flow.reset();
    // 换代次：作废本流程在途的回包。
    m_strategy.invalidateEpoch();
}

void CandidateFlowController::addSeatType(QChar code)
{
    QVector<QChar> &codes = m_context.candidateInfo.allSeatType;
    if (!codes.contains(code)) {
        codes.append(code);
    }
}

void CandidateFlowController::entry(const struct CandidateDateInfo &dInfo)
{
    // 事件由状态机的可用边决定：WaitingDiffDate 只有 Begin 边，
    // 按"有没有改签日期数据"反推事件会永远选 Resume，被状态机拒掉，
    // 流程就永久停在那里。状态白名单也不用手写，转移表自己说了算。
    const bool hasDiffDate = !m_context.candidateInfo.diffDateTrain.isEmpty();
    const core::orderflow::CandidateEvent event = m_flow.entryEvent(hasDiffDate);
    if (event == core::orderflow::CandidateEvent::None) {
        return;
    }

    if (event == core::orderflow::CandidateEvent::Begin) {
        // 只要有一趟车有席别就能候补；第一趟没票不代表整条日期没戏。
        const bool anySeatType = std::any_of(dInfo.train.begin(), dInfo.train.end(),
                                             [](const CandidateTrainInfo &train) {
                                                 return !train.seatType.isEmpty();
                                             });
        if (!anySeatType) {
            return;
        }
    } else {
        // Resume：把本轮车次并进跨日期累积；别的日期还没更新就不能确认。
        for (auto &d : m_context.candidateInfo.diffDateTrain) {
            if (d.date == dInfo.date) {
                d = dInfo;
            } else {
                if (!d.hasUpdate) {
                    return;
                }
            }
        }
    }

    // 换代次与清上下文放在真正开一轮之前：推不动就不动现场，
    // 免得把上一轮在途的回包作废掉。
    // 只推进候补代次：上一轮排队查询的迟到回包不能推进本轮；订单代次不动，
    // 在途订单的轮询回包照常受理。这才是两条流程各自一个 generation 的模型。
    m_strategy.beginEpoch();
    // 每次进入候补流程都从干净的上下文开始，避免上一轮的 reserve_no 残留。
    // 注意 clear() 不动 candidateInfo：跨日期车次是跨多次 candidateEntry 累积的。
    m_context.clear();

    if (event == core::orderflow::CandidateEvent::Begin) {
        m_context.setValue(flowkeys::kCandidateDate, QVariant::fromValue(dInfo));
    }
    applyEvent(event);
}

void CandidateFlowController::cancel()
{
    if (!m_flow.isActive()) {
        return;
    }
    // 取消不是失败：状态机在终态钩子里把类别按「取消」处理，这里不用再清一遍。
    applyEvent(core::orderflow::CandidateEvent::Cancelled);
}

void CandidateFlowController::failIfActive()
{
    // 清理由状态机的终态钩子统一做，这里只负责把还活着的流程推到 Failed。
    // 已经在终态的一侧不再派发，避免迟到的错误把同一轮清理做第二遍。
    if (!m_flow.isActive()) {
        return;
    }
    recordFailure(m_context, core::FailureCategory::SessionExpired, _("登录态失效"));
    applyEvent(core::orderflow::CandidateEvent::Failed);
}

core::orderflow::DispatchResult CandidateFlowController::applyEvent(
    core::orderflow::CandidateEvent event)
{
    // Begin 与 Resume 都是"开一轮候补"，同样在派发前冻结配置、选择快照与轮次暂存。
    if ((event == core::orderflow::CandidateEvent::Begin
         || event == core::orderflow::CandidateEvent::Resume)
        && !m_flow.isActive()) {
        m_context.config = AppConfig::instance().snapshot();
        // 选择快照随这一轮冻结：流程期间界面再改选择也不影响本轮，
        // 下一轮重新开始时才会用上新的那一份。
        m_context.selection = m_pendingSelection;
        m_round = std::make_unique<core::orderflow::CandidateRoundState>();
    }
    const core::orderflow::DispatchResult result = m_flow.dispatch(event, m_context);
    reportDispatchResult(_("候补"), static_cast<int>(event),
                         event == core::orderflow::CandidateEvent::None, result);
    return result;
}

std::optional<core::orderflow::CandidateEvent> CandidateFlowController::handleCandidateCheck(
    const core::ReplyResult &check, const char *stageKey, const QString &stageName)
{
    const CheckDecision decision = classifyCheckFailure(
        m_strategy, m_context, check, stageKey, m_flow.canRetry(), stageName,
        [this]() { applyEvent(core::orderflow::CandidateEvent::Retry); });
    switch (decision) {
    case CheckDecision::Proceed:
        return std::nullopt;
    case CheckDecision::Defer:
        return core::orderflow::CandidateEvent::None;
    case CheckDecision::Fail:
        return core::orderflow::CandidateEvent::Failed;
    }
    return core::orderflow::CandidateEvent::Failed;
}

AppConfig::ConfigSnapshot CandidateFlowController::config() const
{
    // 本流程自己的快照：订单在不在跑都与这里无关。
    return configFor(m_context);
}

int CandidateFlowController::candidateEndMinutes() const
{
    // 流程内被服务端修正过的档位优先；没有修正时用用户配置。
    const int override = currentRound().endMinutesOverride;
    return override >= 0 ? override : config()->candidateSetting.selectedEndCandidateMinutes;
}

core::orderflow::CandidateRoundState &CandidateFlowController::round()
{
    if (!m_round) {
        m_round = std::make_unique<core::orderflow::CandidateRoundState>();
    }
    return *m_round;
}

const core::orderflow::CandidateRoundState &CandidateFlowController::currentRound() const
{
    // 没有活跃轮次时读到的永远是空值：上一轮的残留不会以「看起来像本轮」的形式出现。
    static const core::orderflow::CandidateRoundState empty;
    return m_round ? *m_round.get() : empty;
}

void CandidateFlowController::endRound()
{
    m_round.reset();
}

std::function<void(QNetworkReply *)> CandidateFlowController::reply(
    std::function<void(QNetworkReply *)> handler)
{
    return m_strategy.wrapReply<QNetworkReply>(std::move(handler));
}

void CandidateFlowController::onTerminal(core::orderflow::CandidateFlowState state,
                                         core::FailureCategory category)
{
    m_strategy.stopPollTimer();
    m_strategy.stopRetry();
    m_context.clearCandidate();
    const bool failed = (state == core::orderflow::CandidateFlowFailed);
    if (failed) {
        netStatInc(ECANDIDATEFAILED);
    }
    http().resetRefererUrl();

    // 终态事实只在这里产生一次：候补侧以前完全没有对外通知，
    // 人证核验未通过、排队超过余票、重试预算耗尽都不告诉界面，
    // 界面于是继续抓票，用户看到的是「票没抢到，程序还在一直刷」。
    core::orderflow::FlowTermination termination;
    termination.kind = core::orderflow::FlowKind::Candidate;
    termination.outcome = failed ? core::orderflow::FlowOutcome::Failed
                                 : core::orderflow::FlowOutcome::Cancelled;
    termination.category = failed ? category : core::FailureCategory::None;
    termination.detail = failed ? m_context.failureDetail : QString();
    if (failed && termination.detail.isEmpty()) {
        termination.detail = _("候补失败");
    }
    emit flowTerminated(termination);

    // 轮次内状态随终态销毁：下一轮读到的是一份全新的空暂存。
    endRound();
}

bool CandidateFlowController::prepareCandidateSuccess(const QString &reserve_no)
{
    // 成功信息先放进上下文，等 Completed 事件落到 Succeeded 时由边上的动作取用。
    if (reserve_no.isEmpty()) {
        return false;
    }
    m_context.setValue(flowkeys::kReserveNo, reserve_no);
    return true;
}

bool CandidateFlowController::completeExistingCandidateSuccess()
{
    emit candidateFinished(true, QString(), true);
    endRound();
    return true;
}

bool CandidateFlowController::completeCandidateSuccess()
{
    const QString reserve_no = m_context.value<QString>(flowkeys::kReserveNo);
    QString msg;
    if (config()->paySetting.activePay) {
        msg = _("候补订单提交成功，候补订单号：%1").arg(reserve_no);
    } else {
        msg = _("候补订单提交成功，候补订单号：%1，为避免订单超时取消，请您尽快完成支付").arg(reserve_no);
    }

    logMessage(msg);
    // htmlHref.lineUpPayConfirm
    // 结束任务
    sendCandidateMail();
    m_context.clearCandidate();
    emit wxNotifyReady(msg);
    emit candidateFinished(true, msg, config()->candidateSetting.onlyCandidate);
    // 支付：与订单侧一样只交出「候补成功」这一事实，步骤归状态机。
    if (config()->paySetting.activePay) {
        m_pay.payAfterCandidateSucceeded();
    } else {
        http().resetRefererUrl();
    }
    // 成功也是终态：这一轮的候补暂存到此为止。
    endRound();
    return true;
}

void CandidateFlowController::showCandidateWarn(const QString &face_check_code, bool is_show_qrcode)
{
    if (face_check_code == _("01") ||
        face_check_code == _("11")) {
        logMessage(_("证件信息正在审核中，请您耐心等待，审核通过后可继续完成候补操作"));
    } else if (face_check_code == _("03") ||
               face_check_code == _("13")) {
        logMessage(_("证件信息审核失败，请检查所填写的身份信息内容与原证件是否一致"));
    } else if (face_check_code == _("04") ||
               face_check_code == _("14")) {

        if (!is_show_qrcode) {
            logMessage(_("通过人证一致性核验的用户及激活的“铁路畅行”会员可以提交候补需求，"
                              "请您按照操作说明在铁路12306app上完成人证核验"));
        }
    } else if (face_check_code == _("02") ||
               face_check_code == _("12")) {
        logMessage(_("系统忙，请稍后再试！"));
    }
}

void CandidateFlowController::sendCandidateMail()
{
    if (config()->notifySetting.emailNotify.notifyEmailEnable) {
        QString mailTemplate = "<html>"
                               "<head>"
                               "<meta charset=\"UTF-8\">"
                               "</head>"
                               "<body>"
                               "<p>恭喜您候补车票已经出票成功，请您及时支付，否则订单超时将自动取消，订单详情如下：</p>"
                               "<br />"
                               "<table border=\"1\" style=\"color: #8B1A1A; background-color: #FFFAFA; margin-left: 20px\">"
                               "<tr>"
                               "<td>乘客</td><td>下单时间</td><td>乘车日期</td><td>车次</td><td>席别</td>"
                               "</tr>";
        QString mailContent;
        QDateTime now = QDateTime::currentDateTime();
        mailContent += mailTemplate;
        QString text;
        for (int i = 0; i < m_context.candidateInfo.passengers.size(); i++) {
            mailContent += _("<tr>");
            mailContent += _("<td>%1</td>").arg(m_context.candidateInfo.passengers[i]);
            mailContent += _("<td>%1</td>").arg(now.toString(_("yyyy-MM-dd hh:mm:ss")));
            mailContent += _("<td>");

            for (auto &trainDate : m_context.candidateInfo.diffDateTrain) {
                text += trainDate.date + ("、");
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("</td>");
            text.clear();
            for (auto &trainAtDate : m_context.candidateInfo.diffDateTrain) {
                for (auto &train : trainAtDate.train) {
                    if (!text.contains(train.trainCode))
                    {
                        text += train.trainCode + _("、");
                    }
                }
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("<td>%1</td>").arg(text);
            text.clear();
            for (auto &seatType : m_context.candidateInfo.allSeatType) {
                text += core::SeatTypeCatalog::nameOfSubmitCode(seatType) + _("、");
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("<td>%1</td>").arg(text);
            mailContent += _("</tr>");
            text.clear();
        }
        mailContent += "</table>"
                       "<p>您收到此通知是因为您在<a href=\"https://www.op9.top\">云映程序</a>配置了此邮箱，"
                       "如您未使用<a href=\"https://www.op9.top\">云映程序</a>进行过相关配置或未授权他人使用此邮箱，请忽略本邮件。</p>"
                       "</body>"
                       "</html>";
        emit mailReady(mailContent);
    }
}
