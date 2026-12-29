#ifndef NET_ORDERFLOW_IORDERFLOWSERVICE_H
#define NET_ORDERFLOW_IORDERFLOWSERVICE_H

#include "core/domain/candidate_info.h"
#include "core/domain/passenger.h"
#include "core/domain/submit_draft.h"
#include "core/domain/train_identify_key.h"
#include "core/notify/ticketed_notice.h"
#include "core/orderflow/orderflow.h"

#include <QChar>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

// 界面驱动的订单/候补入口。
//
// app 层只依赖这个接口：它不包含 net 层实现头、appconfig.h，也不暴露状态机、
// 请求构造与 reply 回调。实现（OrderFlowImpl）留在 net 层，NetworkStack 只把
// 接口指针借出去，app 便无法误用实现细节，`check_layers.py` 也可以据此
// 禁止 app 直接 include `net/orderflow/orderflowimpl.h`。
// 订单/候补域是事实事件的生产者；停抓票、放音乐、关候补视图这些动作
// 由 app 层根据这些事实决定，net 不持有界面控制器。
class IOrderFlowService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IOrderFlowService() override = default;

    // 选人/选候补车次快照：抢票开始前设置，属于"选择"输入，不是提交命令。
    virtual void setSelectedPassengerNames(const QStringList &names) = 0;
    // 结构化身份入口：提交串/候补串按 Passenger::operator== 反查完整资料。
    virtual void setSelectedPassengerItems(const QList<core::Passenger> &items) = 0;
    virtual void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                               const QSet<core::TrainIdentifyKey> &selectedTrains) = 0;
    virtual void stopTicketFlows() = 0;
    // 「查询结果 → 选择 → 提交」的唯一命令，只在网络线程执行：
    // 先原子检查 isBusy()，忙时整条丢弃（不会覆盖在途流程的草稿）；
    // 闲时把草稿与选座快照冻结成一份，再开订单流程。所有订单请求只读这份快照。
    // 原来的 prepareSubmit / setSeatSelectionSnapshot / checkUser 三个独立入口已并入此处，
    // 不能再从界面分三步投递——那三步之间会插进下一份查询回包。
    virtual void submitFromQuery(const SubmitTicketDraft &draft, QChar seatType,
                                 const QString &seats, int bedLow, int bedMiddle, int bedHigh) = 0;
    virtual void addCandidateSeatType(QChar code) = 0;
    virtual void candidateEntry(const CandidateDateInfo &dInfo) = 0;

    // 状态查询：两个状态机都是原子量，界面线程可以直接读。
    virtual core::orderflow::OrderFlowState orderState() const = 0;
    virtual core::orderflow::CandidateFlowState candidateState() const = 0;
    virtual bool isBusy() const = 0;

signals:
    // 事实事件：只声明“发生了什么”，界面动作由 AppController 翻译。
    // 文案以前塞在 message 里由 net 拼中文，现在统一由 ticketedNoticeReady 的
    // 值对象承载，模板与本地化归 app 层。
    void orderSucceeded();
    void candidateFinished(bool succeeded, bool onlyCandidate);
    // R2-L2：混合模式下候补因「已有待支付候补订单」被服务端拒绝时发布。
    // 这是稳定状态（不能靠重试解决），AppController 据此在本次会话内关闭
    // 候补分析，直到新一轮抓票（grabStateChanged(true)）复位。与 candidateFinished
    // 分开是为了不把普通失败/会话失效也误判为「永久阻塞」。
    void candidateBlocked();
    // H6：只候补模式遇到「已有待支付候补订单」时发布该事实，
    // 让界面显示常驻待支付横幅与支付引导，而不是静默停止抢票。
    void existingPendingCandidateOrder();
    // 终态事实：订单或候补任一条流程进入失败/取消终态时统一发一次。
    //
    // 失败原因由状态机的终态钩子带出来（会话失效 / 瞬时 / 业务拒绝 /
    // 协议错误 / 致命），界面据此决定停不停抓票，不再靠解析失败文案，
    // 也不再等一个可能永远不来的失败信号——候补侧以前根本没有这个信号。
    void flowTerminated(const core::orderflow::FlowTermination &termination);
    // 出票事实已就绪：net 不生成中文提示、不拼邮件 HTML；
    // 由 app 层 NotificationService 决定文案、模板、渠道与本地化。
    void ticketedNoticeReady(const core::notify::TicketedNotice &notice);
    // 选座/选铺被截断或忽略时给界面一个可见事实（只记日志用户看不到）。
    void seatSelectionNotice(const QString &message);
    // M7：车次因提交失败被自动冻结时发布事实，界面据此给出可见提示与解冻入口。
    void trainFrozen(const QString &trainLabel, int seconds);
};

#endif // NET_ORDERFLOW_IORDERFLOWSERVICE_H
