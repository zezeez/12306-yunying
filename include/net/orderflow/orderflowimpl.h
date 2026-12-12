#ifndef NET_ORDERFLOW_ORDERFLOWIMPL_H
#define NET_ORDERFLOW_ORDERFLOWIMPL_H

#include "core/domain/candidate_info.h"
#include "core/domain/submit_draft.h"
#include "core/log/log_bus.h"
#include "core/orderflow/orderflow.h"
#include "core/orderflow/submit_command.h"
#include "net/contracts/iorderflowservice.h"
#include "net/common/presentationmessages.h"
#include "net/orderflow/candidateflowcontroller.h"
#include "net/orderflow/orderflowcontroller.h"

#include <QThread>

#include <functional>
#include <memory>

// 订单/候补两条流程的门面。
//
// 它只做三件事：把界面命令分派给对应的控制器、把控制器产生的事实事件转成
// 域信号、以及「取消全部」这类必须同时作用于两条流程的动作。
//
// 它自己不再持有任何一轮流程的状态：状态机、策略、上下文、轮次暂存都在各自
// 的控制器里。以前这个类同时实现订单与候补的全部逻辑、约 50 个请求/回包/处理
// 方法，是整个网络层最难推理的对象；现在两个控制器互不认识，订单轮次与候补
// 轮次可以各自独立测试。
class OrderFlowService : public IOrderFlowService
{
    Q_OBJECT
public:
    OrderFlowService(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                     SessionData &session, net::QueryProtocolState &state,
                     ILoginService &login, IQueryService &query, IPayService &pay,
                     net::PresentationMessages messages = {});
    ~OrderFlowService() override;

    // 组合根把"取已发布配置快照"的回调注入到两个控制器（M2）。
    void setConfigProvider(std::function<std::shared_ptr<const ConfigData>()> provider);

    // 界面直接驱动的入口：选人/选候补车次、一条命令启动购票、候选进队、停止流程。
    // 其余方法（请求、回调、状态迁移）只给控制器用。
    void setSelectedPassengerNames(const QStringList &names) override;
    void setSelectedPassengerItems(const QList<core::Passenger> &items) override;
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<core::TrainIdentifyKey> &selectedTrains) override;
    void stopTicketFlows() override;
    void submitFromQuery(const SubmitTicketDraft &draft, QChar seatType,
                         const QString &seats, int bedLow, int bedMiddle, int bedHigh) override;
    void addCandidateSeatType(QChar code) override;
    void candidateEntry(const CandidateDateInfo &dInfo) override;

    // 状态机状态对外可查：原先 SessionData 里的 runStatus/candidateRunStatus
    // 是同一份信息的手工副本，现在统一从这里读。
    core::orderflow::OrderFlowState orderState() const override { return m_order.state(); }
    core::orderflow::CandidateFlowState candidateState() const override { return m_candidate.state(); }
    bool isBusy() const override { return m_order.isActive() || m_candidate.isActive(); }

    // 已勾选的乘车人名：乘车人列表回调要靠它把「已选/未选」分组。
    QStringList grabSelectionNames() const { return m_candidate.passengerNames(); }
    // 本轮订单的服务端凭据：支付/查票要 token 时由组合根读这一份。
    const core::orderflow::SubmitRuntime &orderRuntime() const { return m_order.runtime(); }
    // 登录失效时由会话域调用：把正在跑的两个流程（订单/候补）都推到 Failed。
    void handleError();

private:
    // 运行时线程守卫（P2 补充项）：OrderFlowService 不是 ProtocolClient 子类，
    // 但同样只在网络线程执行。入口被 GUI 线程直接调用时，两个控制器的状态机
    // 会与网络线程并发改写。守卫逻辑与 ProtocolClient::requireNetworkThread 一致。
    // 返回 false 表示已拒绝调用方不得继续。
    bool requireNetworkThread(const char *entry) const
    {
        if (QThread::currentThread() == thread()) {
            return true;
        }
        Q_ASSERT_X(false, entry,
                   "order flow 命令必须经 NetworkExecutor::post() 投递到网络线程");
        const_cast<OrderFlowService *>(this)->logMessage(
            QStringLiteral("OrderFlowService 入口 %1 被跨线程调用，已拒绝")
                .arg(QString::fromLatin1(entry)));
        return false;
    }

    // 显式停止全部：两条流程各派发 Cancelled、停各自的计时器、复位状态机并
    // 同时作废两边的在途回包。只有「取消全部」走这里，单条流程的启动不碰对方。
    void stopAll();
    void logMessage(const QString &message) { m_log.post(message); }

    core::LogBus &m_log;
    OrderFlowController m_order;
    CandidateFlowController m_candidate;
};

#endif // NET_ORDERFLOW_ORDERFLOWIMPL_H
