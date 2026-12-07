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
#include "core/domain/train_description.h"
#include "core/domain/train_identify_key.h"
#include "core/selection/selection_context.h"
#include "core/protocol/ticketqueryresult.h"

class ConfigData;
namespace net { class NetworkExecutor; }
class IQueryService;
class IOrderFlowService;
class SelectionModel;
namespace core { class LogBus; }
namespace core { namespace analysis { struct AnalysisOutcome; } }

namespace app {

// 查询结果的分派器：把「解析 → 抢票分析 → 提交草稿 → 经停补查」从窗口里挪出来。
// 它不碰任何控件：界面侧的文本、选座和车次列表都由宿主注入窄回调，presenter
// 只处理数据并发信号。这样它既不依赖 MainWindow，也不持对话框裸指针。
class QueryPresenter : public QObject {
    Q_OBJECT

public:
    using GrabStateChecker = std::function<bool()>;
    using GrabStopRequest = std::function<void()>;
    using ContextBuilder = std::function<core::SelectionContext()>;
    using TrainAutoAddFilter = std::function<bool(const QString &startTime)>;
    // 判断与添加都以车次身份（core::TrainIdentifyKey）为准：身份由 core 从
    // 结构化字段生成，presenter 与下拉列表用的是同一组字段，不靠展示文本对齐。
    using TrainExistsChecker = std::function<bool(const core::TrainIdentifyKey &trainKey)>;
    using TrainAutoAdder = std::function<void(const core::TrainChoice &choice)>;
    using SeatChoiceReader = std::function<SeatChoice(QChar seatType)>;
    using TrainNoMapReader = std::function<QMap<QString, QString>()>;

    // log 是日志总线：presenter 不再自己声明 logMessage 信号，所有提示统一走
    // core::LogBus，日志只有一个出口（见 ARCHITECTURE.md）。
    explicit QueryPresenter(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, ConfigData *config, SelectionModel *selection,
                            core::LogBus *log, QObject *parent = nullptr);

    void setGrabStateChecker(GrabStateChecker checker);
    void setGrabStopRequest(GrabStopRequest request);
    void setContextBuilder(ContextBuilder builder);
    void setTrainAutoAddFilter(TrainAutoAddFilter filter);

    // 以下四项由 SelectionPanel 提供：presenter 只拿值/发指令，不知道对话框的存在。
    void setTrainExistsChecker(TrainExistsChecker checker);
    void setTrainAutoAdder(TrainAutoAdder adder);
    void setSeatChoiceReader(SeatChoiceReader reader);
    void setTrainNoMapReader(TrainNoMapReader reader);

    // 出发站/到达站/日期变化后，下一轮查询需要重新查一次经停站。
    void setRequeryMidStation(bool requery);

public slots:
    void onTicketData(const core::TicketQueryResult &result);

signals:
    // 渲染留给界面：主窗口把结果交给 TrainTableController::present()。
    void rowsReady(const core::TicketQueryResult &result);
    void clearRowsRequested();

private:
    bool isGrabbing() const;
    void requestGrabStop();
    // 网络线程分析完成后的值结果在 GUI 线程消费；generation 用来丢弃迟到的一轮。
    void onAnalysisOutcome(quint64 generation,
                           const core::analysis::AnalysisOutcome &outcome,
                           const core::TicketQueryResult &result,
                           const QVector<QStringList> &availableTrain);

    net::NetworkExecutor *m_executor = nullptr;

    IQueryService *m_query = nullptr;

    IOrderFlowService *m_orderFlow = nullptr;
    ConfigData *m_config = nullptr;
    SelectionModel *m_selection = nullptr;

    // 日志总线：提示统一从这里出去，presenter 不再自己声明 logMessage 信号。
    core::LogBus *m_log = nullptr;

    GrabStateChecker m_grabStateChecker;
    GrabStopRequest m_grabStopRequest;
    ContextBuilder m_contextBuilder;
    TrainAutoAddFilter m_trainAutoAddFilter;
    TrainExistsChecker m_trainExists;
    TrainAutoAdder m_trainAutoAdder;
    SeatChoiceReader m_seatChoiceReader;
    TrainNoMapReader m_trainNoMapReader;

    bool m_requeryMidStation = true;
    // 只在界面线程读写：每轮查询 +1，旧分析回包按代次丢弃。
    quint64 m_analysisGeneration = 0;

    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;
};

} // namespace app

#endif // APP_QUERYPRESENTER_H
