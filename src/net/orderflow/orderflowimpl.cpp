#include "net/orderflow/orderflowimpl.h"

#include "core/domain/literals.h"
#include "core/session/sessiondata.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/query/queryprotocolstate.h"
#include "net/transport/httptransport.h"

#include <QMetaType>

using namespace core::orderflow;

OrderFlowService::OrderFlowService(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                                   SessionData &session, net::QueryProtocolState &state,
                                   ILoginService &login, IQueryService &query, IPayService &pay,
                                   net::PresentationMessages messages)
    : m_log(log),
      m_order(http, metrics, log, session, state, login, query, pay),
      m_candidate(http, metrics, log, session, state, login, query, pay, std::move(messages))
{
    // 终态事实与出票事实都要跨线程送到界面线程：这两个类型得能投递。
    qRegisterMetaType<core::orderflow::FlowTermination>("core::orderflow::FlowTermination");
    qRegisterMetaType<core::notify::TicketedNotice>("core::notify::TicketedNotice");
    // 事实事件由控制器产生，门面只做转译：界面只认 IOrderFlowService 上的信号，
    // 不认识两个控制器。
    connect(&m_order, &OrderFlowController::orderSucceeded, this, &IOrderFlowService::orderSucceeded);
    connect(&m_order, &OrderFlowController::flowTerminated, this,
            &IOrderFlowService::flowTerminated);
    connect(&m_order, &OrderFlowController::ticketedNoticeReady, this,
            &IOrderFlowService::ticketedNoticeReady);
    connect(&m_order, &OrderFlowController::seatSelectionNotice, this,
            &IOrderFlowService::seatSelectionNotice);
    connect(&m_order, &OrderFlowController::trainFrozen, this,
            &IOrderFlowService::trainFrozen);
    connect(&m_candidate, &CandidateFlowController::candidateFinished, this,
            &IOrderFlowService::candidateFinished);
    connect(&m_candidate, &CandidateFlowController::candidateBlocked, this,
            &IOrderFlowService::candidateBlocked);
    connect(&m_candidate, &CandidateFlowController::existingPendingCandidateOrder, this,
            &IOrderFlowService::existingPendingCandidateOrder);
    connect(&m_candidate, &CandidateFlowController::flowTerminated, this,
            &IOrderFlowService::flowTerminated);
    connect(&m_candidate, &CandidateFlowController::ticketedNoticeReady, this,
            &IOrderFlowService::ticketedNoticeReady);
}

OrderFlowService::~OrderFlowService() = default;

void OrderFlowService::setConfigProvider(
    std::function<std::shared_ptr<const ConfigData>()> provider)
{
    m_order.setConfigProvider(provider);
    m_candidate.setConfigProvider(provider);
}

void OrderFlowService::setSelectedPassengerNames(const QStringList &names)
{
    if (!requireNetworkThread("setSelectedPassengerNames")) {
        return;
    }
    m_candidate.setPassengerNames(names);
}

void OrderFlowService::setSelectedPassengerItems(const QList<core::Passenger> &items)
{
    if (!requireNetworkThread("setSelectedPassengerItems")) {
        return;
    }
    m_candidate.setPassengerItems(items);
}

void OrderFlowService::setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                                     const QSet<core::TrainIdentifyKey> &selectedTrains)
{
    if (!requireNetworkThread("setCandidateSelectionSnapshot")) {
        return;
    }
    m_candidate.setCandidateSelection(seatTypes, selectedTrains);
}

void OrderFlowService::addCandidateSeatType(QChar code)
{
    if (!requireNetworkThread("addCandidateSeatType")) {
        return;
    }
    m_candidate.addSeatType(code);
}

void OrderFlowService::submitFromQuery(const SubmitTicketDraft &draft, QChar seatType,
                                        const QString &seats, int bedLow, int bedMiddle,
                                        int bedHigh)
{
    if (!requireNetworkThread("submitFromQuery")) {
        return;
    }
    // 本方法只在网络线程执行（界面通过 NetworkExecutor::post 投递）。检查 isBusy 与
    // 冻结快照在同一次调用里完成，期间没有别的命令能插进来：这正是修复的核心。
    // 界面线程上的 isBusy() 只是预筛，不能作为并发判断依据。
    const auto command = core::orderflow::freezeSubmitCommand(
        [this]() { return isBusy(); }, draft, seatType, seats, bedLow, bedMiddle, bedHigh);
    if (!command) {
        // 订单/候补正在跑：整条丢弃。既不覆盖在途草稿，也不再派发第二次 Begin
        // （CheckingUser 没有 Begin 边，第二次 Begin 会被状态机拒绝并让流程卡死）。
        logMessage(_("订单流程进行中，本次查询结果不提交"));
        return;
    }
    m_order.start(*command);
}

void OrderFlowService::candidateEntry(const struct CandidateDateInfo &dInfo)
{
    if (!requireNetworkThread("candidateEntry")) {
        return;
    }
    // 候选入口同样由查询结果驱动，也只在网络线程执行。订单流程在跑时整条丢弃：
    // 即便不丢弃，候补也只推进自己的代次，不会再像单一 m_flowEpoch 那样把
    // 在途订单回包全部作废。候选流程自身的 WaitingDiffDate 重试不受影响。
    if (m_order.isActive()) {
        logMessage(_("订单流程进行中，本次查询结果不进入候补"));
        return;
    }
    m_candidate.entry(dInfo);
}

void OrderFlowService::stopTicketFlows()
{
    if (!requireNetworkThread("stopTicketFlows")) {
        return;
    }
    stopAll();
}

void OrderFlowService::stopAll()
{
    if (m_order.isActive()) {
        m_order.cancel();
    }
    if (m_candidate.isActive()) {
        m_candidate.cancel();
    }
    // 「取消全部」是唯一会同时作废两条流程在途回包的地方：单条流程的启动
    // 只推进自己的代次，不能靠代次间接取消对方。整个停止在同一次调用里同步
    // 完成，期间没有回包能插进来。
    m_order.stopAndReset();
    m_candidate.stopAndReset();
    // H7：注销/会话失效经 stopTicketFlows() 拆会话时一并清掉上一账号的选择快照。
    m_candidate.clearPendingSelection();
}

void OrderFlowService::handleError()
{
    if (!requireNetworkThread("handleError")) {
        return;
    }
    // 清理由状态机的终态钩子统一做，这里只负责把还活着的流程推到 Failed。
    // 两个流程各自持有状态：登录失效时如果只推订单流，候补流会停在排队/确认中间态，
    // 之后的回调继续按旧状态推进，界面上看起来“候补还在跑”。
    // 已经在终态的一侧不再派发，避免迟到的错误把同一轮清理做第二遍。
    m_order.failIfActive();
    m_candidate.failIfActive();
}
