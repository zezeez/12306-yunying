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

// 查询结果的分派器：把「解析 → 抢票分析 → 提交草稿 → 经停补查」从窗口里挪出来。
// 它不碰任何控件：界面侧的文本、选座和车次列表都由宿主注入窄回调，presenter
// 只处理数据并发信号。这样它既不依赖 MainWindow，也不持对话框裸指针。
class QueryPresenter : public QObject {
    Q_OBJECT

public:
    using GrabStopRequest = std::function<void()>;
    using TrainAutoAddFilter = std::function<bool(const QString &startTime)>;
    // 判断与添加都以车次身份（core::TrainIdentifyKey）为准：身份由 core 从
    // 结构化字段生成，presenter 与下拉列表用的是同一组字段，不靠展示文本对齐。
    using TrainExistsChecker = std::function<bool(const core::TrainIdentifyKey &trainKey)>;
    using TrainAutoAdder = std::function<void(const core::TrainChoice &choice)>;
    using SeatChoiceReader = std::function<SeatChoice(QChar seatType)>;
    using TrainNoMapReader = std::function<QMap<QString, QString>()>;

    // log 是日志总线：presenter 不再自己声明 logMessage 信号，所有提示统一走
    // core::LogBus，日志只有一个出口（见 ARCHITECTURE.md）。
    explicit QueryPresenter(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, const ConfigData *config, SelectionModel *selection,
                            core::LogBus *log, QObject *parent = nullptr);

    void setGrabStopRequest(GrabStopRequest request);
    void setTrainAutoAddFilter(TrainAutoAddFilter filter);
    // 界面发起查询时登记代次；回包带着同一代次回来，早于此的迟到结果直接丢弃。
    void setAnalysisGeneration(quint64 generation);

    // 以下四项由 SelectionPanel 提供：presenter 只拿值/发指令，不知道对话框的存在。
    void setTrainExistsChecker(TrainExistsChecker checker);
    void setTrainAutoAdder(TrainAutoAdder adder);
    void setSeatChoiceReader(SeatChoiceReader reader);
    void setTrainNoMapReader(TrainNoMapReader reader);

    // 出发站/到达站/日期变化后，下一轮查询需要重新查一次经停站。
    void setRequeryMidStation(bool requery);

public slots:
    // 回包线程已经算完分析；这里只消费值对象：渲染、文案、提交草稿与补查。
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
    SeatChoiceReader m_seatChoiceReader;
    TrainNoMapReader m_trainNoMapReader;

    bool m_requeryMidStation = true;
    // 只在界面线程读写：界面发起查询时登记代次，旧回包按代次丢弃。
    core::flow::RoundToken m_analysisGeneration;

    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;
};

} // namespace app

#endif // APP_QUERYPRESENTER_H
