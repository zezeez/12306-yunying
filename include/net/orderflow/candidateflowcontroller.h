#ifndef NET_ORDERFLOW_CANDIDATEFLOWCONTROLLER_H
#define NET_ORDERFLOW_CANDIDATEFLOWCONTROLLER_H

#include "core/domain/candidate_info.h"
#include "core/domain/grabselection.h"
#include "core/notify/ticketed_notice.h"
#include "core/orderflow/orderflow.h"
#include "core/orderflow/round_state.h"
#include "net/common/presentationmessages.h"
#include "net/orderflow/flowcontroller.h"

#include <functional>
#include <memory>
#include <optional>

class QNetworkReply;

// 候补这一条流程：状态机、策略、上下文、轮次暂存、请求与回包全在这里。
//
// 它不认识订单：订单的草稿与服务端凭据一个都不在这个类里。两条流程因此可以
// 各自独立测试、各自独立推理，候补轮次也读不到订单的令牌与草稿。
class CandidateFlowController : public FlowController
{
    Q_OBJECT
public:
    CandidateFlowController(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                            SessionData &session, net::QueryProtocolState &state,
                            ILoginService &login, IQueryService &query, IPayService &pay,
                            net::PresentationMessages messages = {});
    ~CandidateFlowController() override;

    // 状态机状态对外可查：原先 SessionData 里的 candidateRunStatus 是同一份信息的
    // 手工副本，现在统一从这里读。
    core::orderflow::CandidateFlowState state() const { return m_flow.state(); }
    bool isActive() const { return m_flow.isActive(); }

    // 界面在流程开始前投递的选择快照：乘车人名单与候补席别/车次。
    // 它是流程的输入而不是某一轮的产物，所以放在控制器上而不是轮次暂存里；
    // 流程一开始就把这份输入冻结进 CandidateContext，流程期间只读冻结的那份。
    void setPassengerNames(const QStringList &passengerNames);
    // 结构化身份入口：生成候补提交串时按 operator== 反查，不再按展示串猜人。
    void setPassengerItems(const QList<core::Passenger> &passengerItems);
    void setCandidateSelection(const QList<QString> &candidateSeatTypes,
                                const QSet<core::TrainIdentifyKey> &candidateTrains);
    QStringList passengerNames() const { return m_pendingSelection.passengerNames; }
    QList<core::Passenger> passengerItems() const { return m_pendingSelection.passengerItems; }
    // 候选座别：界面拼选择上下文时读这一份，不碰 SessionData。
    const QVector<QChar> &allSeatTypes() const { return m_context.candidateInfo.allSeatType; }
    // 分析过程中发现的新座别：由订单流追加到候选信息，界面只发请求。
    void addSeatType(QChar code);

    // 候选入口：查询结果驱动。已有改签日期数据时直接 Resume 进确认。
    void entry(const CandidateDateInfo &dInfo);
    // 用户取消这一条流程。
    void cancel();
    // 登录失效：把还活着的候补流程推到 Failed。
    void failIfActive();
    // 停止任务后复位：上一轮的终态不会自己离开 Idle。
    void reset() { m_flow.reset(); }
    // 「取消全部」里对本流程做的事：停计时器与重试排期、复位状态机、作废在途回包。
    void stopAndReset();
    // 会话拆卸（注销/登录失效）：清空上一账号的待用选择快照。
    void clearPendingSelection();

signals:
    void candidateFinished(bool succeeded, bool onlyCandidate);
    // R2-L2：混合模式下「已有待支付候补单」的会话级阻断事实。发一次后本会话
    // 不再重复投递 candidateEntry，直到下一轮抓票（grabStateChanged(true)）复位。
    void candidateBlocked();
    // H6：只候补模式遇到「已有待支付候补订单」的稳定事实。
    void existingPendingCandidateOrder();
    // 终态事实：候补这一条流程进入失败/取消终态时统一发一次。
    // 以前候补失败完全没有对外通知，人证核验未通过、排队超过余票、
    // 重试预算耗尽都不告诉界面，界面于是继续抓票。
    void flowTerminated(const core::orderflow::FlowTermination &termination);
    void ticketedNoticeReady(const core::notify::TicketedNotice &notice);

private:
    void configureMachine();
    // 状态推进的唯一出口：dispatch 的返回值在这里被消费。
    core::orderflow::DispatchResult applyEvent(core::orderflow::CandidateEvent event);
    // 把共用决策映射成候补状态机的事件类型。
    std::optional<core::orderflow::CandidateEvent> handleCandidateCheck(
        const core::ReplyResult &check, const char *stageKey, const QString &stageName);

    ProtocolClient::ConfigSnapshot config() const;
    // 候补截止时间：服务端只提供有限的档位，流程里会被修正到最接近的一档。
    // 这个是运行期状态，改在流程内保存，不再回写用户配置。
    int candidateEndMinutes() const;
    // 本轮候补的暂存：随 Begin/Resume 创建、随终态销毁。
    core::orderflow::CandidateRoundState &round();
    const core::orderflow::CandidateRoundState &currentRound() const;
    void endRound();

    // 包裹回包：各自捕获发起时本流程的代次，停止或本流程重开后旧回包直接丢弃。
    std::function<void(QNetworkReply *)> reply(std::function<void(QNetworkReply *)> handler);

    // 终态清理钩子：状态机进入 Failed/Cancelled 时统一调用。
    void onTerminal(core::orderflow::CandidateFlowState state, core::FailureCategory category);
    void showCandidateWarn(const QString &face_check_code, bool is_show_qrcode);
    bool prepareCandidateSuccess(const QString &reserve_no);
    bool completeExistingCandidateSuccess();
    bool completeCandidateSuccess();

    // T6：从冻结配置快照算出额外候补日期；在 Begin 时并发预取，
    // 并在 getCandidateQueueNumReply 后复用同一口径消费缓存。
    QStringList extraCandidateDates() const;
    void prefetchExtraCandidateDates();
    // 把已缓存的预取结果应用到 diffDateTrain；返回是否所有日期都已更新。
    bool applyDiffDatePrefetchToContext();
    void queryDiffDateTicket(const QString &date);
    void queryDiffDateTicketReply(QNetworkReply *reply, const QString &date);
    core::orderflow::CandidateEvent processDiffDateTicketReply(QNetworkReply *reply, const QString &date);
    bool chechFace();
    void checkFaceReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processCheckFaceReply(QNetworkReply *reply);
    bool submitCandidateOrderRequest();
    void submitCandidateOrderRequestReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processSubmitCandidateOrderRequestReply(QNetworkReply *reply);
    bool passengerInitApi();
    void passengerInitApiReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processPassengerInitApiReply(QNetworkReply *reply);
    bool getCandidateQueueNum();
    void getCandidateQueueNumReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processGetCandidateQueueNumReply(QNetworkReply *reply);
    bool startCandidateDiffDateQueries();
    QString generateCandidateTicketInfo();
    bool confirmHB();
    void confirmHBReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processConfirmHBReply(QNetworkReply *reply);
    bool requestCandidateQueue();
    void candidateQueryQueueReply(QNetworkReply *reply);
    core::orderflow::CandidateEvent processCandidateQueryQueueReply(QNetworkReply *reply);

    // 每条流程一份策略对象：代次、重试预算/计时器、状态校验、回包包装都在里面。
    core::orderflow::FlowStrategy m_strategy;
    core::orderflow::CandidateFlow m_flow;
    // 一轮流程的数据都放在上下文里，动作之间不再用成员传值。
    core::orderflow::CandidateContext m_context;
    // 本轮候补的暂存：Begin/Resume 时创建、终态时销毁。
    std::unique_ptr<core::orderflow::CandidateRoundState> m_round;
    // 界面投递的选择输入（乘车人、候补席别与车次）：还没开始一轮时的待用值。
    // Begin/Resume 时它被冻结进 m_context.selection，之后本轮只读冻结的那份。
    GrabSelection m_pendingSelection;
    // 展示层文案（由 app 注入）：分析层只给事实，措辞在这里拼。
    net::PresentationMessages m_messages;
};

#endif // NET_ORDERFLOW_CANDIDATEFLOWCONTROLLER_H
