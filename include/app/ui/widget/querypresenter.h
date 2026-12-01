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

#include "core/analysis/selection_context.h"
#include "core/protocol/ticketqueryresult.h"

class ConfigData;
namespace net { class NetworkExecutor; }
class IQueryService;
class IOrderFlowService;
class SeatDialog;
class TrainNoDialog;
class SelectionModel;

namespace app {

// 查询结果的分派器：把「解析 → 抢票分析 → 提交草稿 → 经停补查」从窗口里挪出来。
// 它不碰任何控件，只发信号；界面线程读到的控件状态由外部以回调注入，
// 这样它既不依赖 MainWindow，也不在界面线程之外碰界面对象。
class QueryPresenter : public QObject {
    Q_OBJECT

public:
    using GrabStateChecker = std::function<bool()>;
    using GrabStopRequest = std::function<void()>;
    using ContextBuilder = std::function<core::SelectionContext()>;
    using TrainAutoAddFilter = std::function<bool(const QString &startTime)>;

    explicit QueryPresenter(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, ConfigData *config, SelectionModel *selection,
                            TrainNoDialog *trainNoDialog, SeatDialog *seatDialog,
                            QObject *parent = nullptr);

    void setGrabStateChecker(GrabStateChecker checker);
    void setGrabStopRequest(GrabStopRequest request);
    void setContextBuilder(ContextBuilder builder);
    void setTrainAutoAddFilter(TrainAutoAddFilter filter);

    // 出发站/到达站/日期变化后，下一轮查询需要重新查一次经停站。
    void setRequeryMidStation(bool requery);

public slots:
    void onTicketData(const core::TicketQueryResult &result);

signals:
    // 渲染留给界面：主窗口把结果交给 TrainTableController::present()。
    void rowsReady(const core::TicketQueryResult &result);
    void clearRowsRequested();
    void logMessage(const QString &message);

private:
    bool isGrabbing() const;
    void requestGrabStop();

    net::NetworkExecutor *m_executor = nullptr;

    IQueryService *m_query = nullptr;

    IOrderFlowService *m_orderFlow = nullptr;
    ConfigData *m_config;
    SelectionModel *m_selection;
    TrainNoDialog *m_trainNoDialog;
    SeatDialog *m_seatDialog;

    GrabStateChecker m_grabStateChecker;
    GrabStopRequest m_grabStopRequest;
    ContextBuilder m_contextBuilder;
    TrainAutoAddFilter m_trainAutoAddFilter;

    bool m_requeryMidStation = true;
};

} // namespace app

#endif // APP_QUERYPRESENTER_H
