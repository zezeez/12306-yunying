#ifndef APP_QUERYPRESENTER_H
#define APP_QUERYPRESENTER_H

#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include <functional>

#include "app/state/selection_io.h"
#include "core/flow/request_token.h"
#include "core/domain/train_description.h"
#include "core/domain/train_identify_key.h"
#include "core/selection/selection_context.h"
#include "core/selection/analysis_batch.h"
#include "core/protocol/ticketqueryresult.h"

class ConfigData;
namespace net { class NetworkExecutor; }
class IQueryService;
class IOrderFlowService;
class SelectionModel;
namespace core { class LogBus; }

namespace app {

// 查询结果的分派器：把「解析结果 → 渲染 → 文案 → 终态」留在界面线程。
// 它不碰任何控件：界面侧的文本、车次列表都由宿主注入窄回调，presenter 只处理数据并发信号。
//
// 收敛：下单/候补/补查命令已不在本类组装。查询发起时界面选择被冻结进
// AnalysisRequest，网络线程在回包分析后由 buildFlowCommands() 直接产出命令并
// 经 NetworkStack 同步执行。本类只消费 ticketAnalysisReady 做渲染、日志与终态。
class QueryPresenter : public QObject {
    Q_OBJECT

public:
    using GrabStopRequest = std::function<void()>;
    using TrainAutoAddFilter = std::function<bool(const QString &startTime)>;
    // 判断与添加都以车次身份（core::TrainIdentifyKey）为准：身份由 core 从
    // 结构化字段生成，presenter 与下拉列表用的是同一组字段，不靠展示文本对齐。
    using TrainExistsChecker = std::function<bool(const core::TrainIdentifyKey &trainKey)>;
    using TrainAutoAdder = std::function<void(const core::TrainChoice &choice)>;

    // log 是日志总线：presenter 不自己声明 logMessage 信号，所有提示统一走
    // core::LogBus，日志只有一个出口（见 ARCHITECTURE.md）。
    explicit QueryPresenter(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, const ConfigData *config, SelectionModel *selection,
                            core::LogBus *log, QObject *parent = nullptr);

    void setGrabStopRequest(GrabStopRequest request);
    void setTrainAutoAddFilter(TrainAutoAddFilter filter);
    // 由 QuerySessionController 登记当前代次；本类只做等值过滤，不自增。
    void setAnalysisGeneration(quint64 generation);
    // 最近一次被接受的回包是否显示「尚未开售」（无可预订行且无提交 token）；
    // 只在界面线程读写，供 querySettled 处理器驱动定时抢票的 100ms 补查。
    bool lastAnalysisNotOnSale() const { return m_lastAnalysisNotOnSale; }

    // 以下两项由 SelectionPanel 提供：presenter 只发控件意图，不知道对话框的存在。
    void setTrainExistsChecker(TrainExistsChecker checker);
    void setTrainAutoAdder(TrainAutoAdder adder);

public slots:
    // 回包线程已经算完分析；这里只消费值对象：渲染、文案、终态。
    void onTicketAnalysisReady(const core::analysis::TicketQueryAnalysis &analysis);

signals:
    // 渲染留给界面：主窗口把结果交给 TrainTableController::present()。
    void rowsReady(const core::TicketQueryResult &result);
    void clearRowsRequested();
    // 本轮查询的唯一终态事实（评审 H4）：无论有结果、零结果还是下单成功后
    // 丢弃结果，都会发一次。主窗口只在这里清忙态/停看门狗，忙态不再依赖
    // "有数据"这个副产物。迟到（代次过期）的回包不发，避免提前解锁下一轮。
    void querySettled();

private:
    void requestGrabStop();

    // 保留构造参数以维持组合根/测试的装配形状，但收敛后命令不经本类投递，
    // 这几个依赖已不再参与分派（仅 m_orderFlow 读原子状态、m_config 读文案）。
    net::NetworkExecutor *m_executor = nullptr;
    IQueryService *m_query = nullptr;
    IOrderFlowService *m_orderFlow = nullptr;
    const ConfigData *m_config = nullptr;
    SelectionModel *m_selection = nullptr;

    // 日志总线：提示统一从这里出去，presenter 不再自己声明 logMessage 信号。
    core::LogBus *m_log = nullptr;

    GrabStopRequest m_grabStopRequest;
    TrainAutoAddFilter m_trainAutoAddFilter;
    TrainExistsChecker m_trainExists;
    TrainAutoAdder m_trainAutoAdder;

    // 只在界面线程读写：界面发起查询时登记代次，旧回包按代次丢弃。
    core::flow::RoundToken m_analysisGeneration;
    bool m_lastAnalysisNotOnSale = false;
    // #17：本轮已自动增开的车次键，避免同一回包里重复构造/增开同一车次。
    QSet<core::TrainIdentifyKey> m_autoAddedThisRound;

    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;
};

} // namespace app

#endif // APP_QUERYPRESENTER_H
