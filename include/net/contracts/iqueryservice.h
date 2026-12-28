#ifndef NET_IQUERYSERVICE_H
#define NET_IQUERYSERVICE_H

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include "net/common/querytype.h"
#include "core/domain/passenger.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_identify_key.h"
#include "core/protocol/feedback.h"
#include "core/protocol/saletime.h"
#include "core/protocol/stopstation.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/selection/analysis_batch.h"

// 查票域对界面的唯一接口：余票/车站票/经停站/乘车人/起售时间/临客时刻的入口，
// 以及查询结果、乘车人快照等回调信号。
//
// 界面只认识这个类，不认识 QueryTicket；QueryTicket 继承它并 emit 这些信号。
//
// 线程契约（显式写在这里，调用点不再靠猜）：
//   * 网络线程：所有命令入口。界面必须经 NetworkExecutor::post() 投递，
//     实现内部各方法都会校验线程归属，release 下也不会静默跨线程执行；
//   * A2：tryBeginTicketQuery() / isTicketQueryInFlight() 虽只碰原子量，
//     已退化为 net 内部执行期状态与测试探针——GUI 单飞名额由 app 侧
//     QuerySessionController 持有，界面代码不得直调这两个方法；
//   * F34：两处 single-flight 是刻意的双层防御，不是重复实现：app 侧名额
//     决定"要不要发这一轮"，net 侧原子量决定"这一条命令能否真的执行"。
//     两者职责不同，禁止把任一侧改成对另一侧的远程查询。
//   * 所有信号都以 QueuedConnection 语义跨到界面线程（载荷是 core 值类型）。
//
// 载荷一律是 core 里的值类型：协议回包在 net 层就解包成有名字的字段，
// 界面不再自己摸字符串键。
class IQueryService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IQueryService() override = default;

    virtual void leftTicketInit() = 0;
    // 网络线程入口：预热余票接口所在主机（kyfw）的连接缓存，不发送业务请求。
    // 定时抢票在开售前几秒调用，避免 T0 首轮查询还要现做 TCP+TLS 握手。
    virtual void preconnectTicketHost() = 0;
    // 发起一轮余票查询。正常路径由 app 侧 QuerySessionController 先占位；
    // input 是界面在发起查询时冻结的分析输入（选择、配置与代次）；
    // 车次行由 net 在同一次回包里补齐，分析与回包一次完成。
    virtual void queryTicket(const core::analysis::AnalysisRequest &input) = 0;
    // NET_THREAD_EXEMPT：任意线程可调用（实现只碰原子量），不是网络命令。
    // 同步占用"一轮余票查询"的名额；成功返回 true，调用方随后必须投递
    // queryTicket()；返回 false 表示已有一轮在途或已被占用。
    // 界面必须在推进代次之前完成占位：只读在途标志存在竞态窗口——两次
    // 快速触发（双击、定时器与手点重合）都可能在网络线程启动前读到"空闲"，
    // 后一次仍会推进代次并被网络侧丢弃，结果被 presenter 当成过期结果。
    virtual bool tryBeginTicketQuery() = 0;
    // 网络线程入口：放弃当前这轮余票查询，abort 在途请求并释放单飞名额。
    // 界面须经 NetworkExecutor::post() 投递；迟到的回包会被忽略，不会
    // 再触发分析或更新表格。
    virtual void cancelTicketQuery() = 0;
    // 任意线程可读：当前是否有一轮余票查询已占位或在途。
    virtual bool isTicketQueryInFlight() const = 0;
    // 以下均为网络线程入口。
    virtual void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType) = 0;
    virtual void getPassengerInfo() = 0;
    virtual void installStationDirectory(const StationDirectory &dir) = 0;
    virtual QString stationCode(const QString &stationName) const = 0;
    // M23：起售时间链路同样携带界面代次，回包/超时/失败按代次丢弃迟到事实。
    virtual void queryScName(const QString &staCode, quint64 generation) = 0;
    virtual void queryAllCacheSaleTime(quint64 generation) = 0;
    virtual void queryLcTime(const QString &staCode, const QString &date,
                             quint64 generation) = 0;
    // 经停/中间站查询的重启入口：界面只表达「用这组选择重新开始」，
    // 具体由谁执行（MidTrainQuery）由组合根接线，查票域不认识它。
    // 网络线程入口：界面经 NetworkExecutor::post() 投递（与其它命令一致），
    // 实现不再自我转线程——否则接口上"可以直接调"与"必须投递"两种理解并存。
    virtual void restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                        const QMap<QString, QString> &trainNoMap,
                                        const QList<QString> &selectedSeatType,
                                        int passengerCount) = 0;
    // 冻结车次列表：查询当前快照、手动解冻选中车次、清空全部冻结。
    // 网络线程入口：界面须经 NetworkExecutor::post() 投递；结果统一经
    // frozenTrainsUpdated 信号以值快照推回界面（空表也会发空 Map 供清空界面）。
    virtual void requestFrozenTrainSnapshot() = 0;
    virtual void removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys) = 0;
    virtual void clearFrozenTrains() = 0;

signals:
    // 回包解析后随即完成分析，一份值对象交给界面：原始结果、可预订行与分析事实。
    void ticketAnalysisReady(const core::analysis::TicketQueryAnalysis &analysis);
    // 经停站表已就绪。
    void stopStationResultReceived(const core::StopStationTable &table);
    // P1-18：停靠站查询失败（HTTP/协议错误）的事实，供界面非模态提示。
    void stopStationFailed(const QString &reason);
    // 乘车人发结构化值对象（姓名+证件号+票种身份），不再发拼出来的展示串。
    // 界面据此用 Passenger::operator== 判定"同一人"，同名成人/学生互不混淆；
    // 展示串由 Passenger::displayName() 统一生成。sessionData 里仍是同一批资料。
    void passengerListsUpdated(const QList<core::Passenger> &selected,
                               const QList<core::Passenger> &unselected);
    // 起售车站查询结果（车站代码 → 站名），携带本轮代次。
    void saleTimeStationsReceived(quint64 generation, const core::SaleTimeStations &stations);
    // 全站缓存起售时刻。
    void saleTimeCatalogReceived(quint64 generation, const core::SaleTimeCatalog &catalog);
    // 同城换乘时刻表。
    void relayTimeListReceived(quint64 generation, const core::RelayTimeList &relays);
    // 查票过程发现登录态已失效：事实，是否停抓票、要不要收起乘车人窗口由 app 层决定。
    void sessionExpired();
    // 结构化反馈：发送方给出严重程度与可否重试，界面据此决定落点，
    // 不再用中文关键字猜测"这是不是错误"。
    //
    // 评审 M2：查询失败与乘车人提示是两种语义，不能共用 infoMessage——
    // GUI 曾把每条 infoMessage 都当作本轮查询结束并停掉看门狗，导致查询
    // 在途时的乘车人提示误停超时保护。拆成两个信号后，只有 queryFailed
    // 才允许 settle/清忙态。
    // F10：失败事实必须携带本轮 generation；界面用 QuerySessionController::settle(gen)
    // 校验身份，旧轮失败不得结算新轮（成功路径的 analysis.generation 同理）。
    void queryFailed(quint64 generation, const core::FeedbackMessage &message);
    // 非查询轮的提示（如乘车人列表 notify_for_gat），只展示，不影响查询状态。
    void passengerNotice(const core::FeedbackMessage &message);
    // 乘车人刷新终态：无论成功/失败/空态都发一次，界面据此解除刷新按钮忙碌态。
    void passengerRefreshFinished(bool ok);
    // 起售时间/同城换乘查询失败或超时（链路上任一环节失败都发一次）。
    void saleTimeQueryFailed(quint64 generation, const QString &reason);
    // 收敛：回包分析完成后，网络线程直接从冻结输入组装出下单/候补/补查命令，
    // 由 IQueryService 发布。NetworkStack 在网络线程内直连 OrderFlowService，
    // 不再绕回 GUI 读选座快照再 post 回来。GUI 只消费 ticketAnalysisReady 做渲染。
    void flowCommandsReady(const core::analysis::FlowCommands &commands);
    // 冻结车次表变化（新增冻结、1Hz 倒计时、到期移除、手动解冻）或手动请求快照时发出。
    // 键是结构化车次身份，int 是剩余冻结秒数；在网络线程 emit，界面用 QueuedConnection 接收。
    void frozenTrainsUpdated(const QMap<core::TrainIdentifyKey, int> &frozenTrains);
};

#endif // NET_IQUERYSERVICE_H
