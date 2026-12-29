#ifndef APP_UI_WIDGET_TRAINTABLECONTROLLER_H
#define APP_UI_WIDGET_TRAINTABLECONTROLLER_H

#include <QByteArray>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <functional>
#include <utility>

#include "core/domain/train_identify_key.h"

class QTableView;
class QWidget;
class QLabel;
class QEvent;
class QStandardItemModel;
class QMenu;
class QAction;
class ButtonDelegate;
class ConfigData;
class SelectionPanel;
class QModelIndex;

namespace core {
struct TicketQueryResult;
struct TrainRowResult;
class LogBus;
}

namespace app {

class TrainTableWidget;

// P1-32：present() 的渲染结果。界面据此写摘要与筛选提示，
// 不再只靠一个 bool 猜"是不是有车次被过滤"。
struct TrainTablePresentInfo {
    bool filtered = false;       // shown != total
    int shown = 0;               // 过滤后展示的车次数（含运行图调整行）
    int total = 0;               // 回包车次总数
    QStringList activeFilters;   // 本轮生效的筛选条件描述（时间/车型/同城站）
};

// 车次表格：视图、模型、两个代理、右键菜单和“余票/票价”两种显示模式都在这里。
// 主窗口只负责把表格放进布局，业务侧只说要渲染哪些行。
class TrainTableController : public QObject
{
    Q_OBJECT

public:
    // log 是日志总线：控制器不再自己声明 logMessage 信号，汇总提示统一走
    // core::LogBus，日志只有一个出口（见 ARCHITECTURE.md）。
    TrainTableController(SelectionPanel *selection, const ConfigData *config, core::LogBus *log,
                         QObject *parent = nullptr);
    ~TrainTableController() override;

    // 视图放在控制器自持的容器里：布局接管的是容器，视图的所有权始终属于 Qt 父子树，
    // 控制器不再手动 delete 已入布局的 widget（那会造成二次释放）。
    QWidget *viewHost() const;
    QTableView *view() const;
    // 右键"停靠站"用：从选中行取车次/发站/到站的数据字段，交给 StopStationFlow。
    // 表格细节留在这里，流程只拿字符串。
    QStringList selectedStopStationArgs() const;
    // 渲染一行批数据（余票、价格、备注按钮、车型图标）。
    void showRows(const core::TrainRowResult &result);
    void clearRows();
    // 抢票期间禁用备注按钮与右键菜单，结束后恢复。
    void setFlowActive(bool active);
    // 渲染一批查询结果：过滤、写表格、同步“已选车次”、汇总日志。
    // 抢票中或已有流程在跑时只写表格行，跳过耗时的统计。
    // 返回值：本轮展示/过滤统计与已启用条件，供主窗口写结果摘要与筛选提示；
    // 无配置时返回全 0 且 filtered=false。
    TrainTablePresentInfo present(const core::TicketQueryResult &queryResult);
    // 按“余票/票价”模式重写全部席别单元格。
    void applyShowType(bool showPrice);
    // 默认精简列：隐藏低频席别列，保留关键决策列；“显示全部席别列”可切回完整 18 列。
    void setDetailMode(bool detail);
    bool isDetailMode() const { return m_detailMode; }
    // 表头宽度与排序指示器持久化：主窗口在 saveUiState/restoreUiState 中调用。
    QByteArray saveHeaderState() const;
    void restoreHeaderState(const QByteArray &state);
    // 车型显隐与抢票状态由主窗口注入，控制器不反向依赖对话框对象。
    void setShowTypesProvider(std::function<QVector<bool>()> provider);
    void setGrabActiveChecker(std::function<bool()> checker);
    // 余票/票价显示由主窗口持有，不再从配置模型读取。
    void setShowPriceProvider(std::function<bool()> provider) { m_showPriceProvider = std::move(provider); }
    // L11：右键菜单按停靠站查询忙态禁用并提示。
    void setStopStationBusyChecker(std::function<bool()> checker) { m_stopStationBusyChecker = std::move(checker); }
    // 增开列车是否落在允许的时间窗内。
    bool canAddNewTrain(const QString &trainTime) const;
    // 空表时的占位文案（未查询 / 查询中 / 无结果）。
    void setPlaceholder(const QString &text);
    // M4：服务端有车次但被筛选条件全部隐藏时的占位（含“调整筛选”可点链接）。
    void setFilteredEmptyPlaceholder(const QStringList &activeFilters);
    // 查询失败：空状态覆盖层切换为错误态（红字 + 可理解的失败原因）。
    void setQueryError(const QString &message);
    // 失败/超时/停止收尾：仅当表为空时把“正在查询…”占位换成错误态；
    // 表非空时保留上一轮结果，不让失败覆盖可用数据。
    void settleResultTableOnFailure(const QString &message);
    // 发起查询：显示“正在查询…”。同条件刷新保留上一轮结果行，避免闪烁；
    // 查询条件变化由 MainWindow 显式 clearRows() 后再调用本方法。
    void setQueryPending();

signals:
    void stopStationRequested();
    // M14/M15：不可订行加入被拒与 Esc 行为提示，交给主窗口呈现 Toast/状态栏。
    void rowWarning(const QString &message);
    // M4：空态占位里的“调整筛选”链接被点击/回车触发。
    void filterAdjustRequested();

protected:
    // 视口尺寸变化时把空状态覆盖层重新铺满。
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    core::TrainIdentifyKey rowKey(int row) const;
    bool isRowBookable(int row) const;
    void showRowWarning(const QString &message);
    void createRightMenu();
    void selectRows(bool add);
    void toggleTrainAtRow(int row);
    void toggleTrain(const core::TrainIdentifyKey &key);
    void addTrainFromRemark(const QModelIndex &index);
    // 混合列宽：关键列定宽，席别列紧凑；精简模式由摘要列吸收剩余宽度，
    // 完整模式下摘要列隐藏，才由备注列吸收。跨模式/恢复状态后统一收口。
    void applyColumnWidths();
    // L54：当前排序列被隐藏时把排序迁到可见列（不静默换成摘要列）。
    void reconcileSortColumn();
    void applyStretchColumn();
    void updateEmptyState();
    // 把“已加入抢票清单”的车次行标出来（背景 + 车次列对勾图标）。
    void refreshSelectedRows();
    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;

    QWidget *m_viewHost = nullptr;
    QTableView *m_view = nullptr;
    QLabel *m_hintLabel = nullptr;   // P0-2：表格下方的常驻操作提示
    QLabel *m_emptyLabel = nullptr;
    QStandardItemModel *m_model = nullptr;
    QMenu *m_rightMenu = nullptr;
    QAction *m_showStopStationAction = nullptr;
    std::function<bool()> m_stopStationBusyChecker;
    ButtonDelegate *m_remarkDelegate = nullptr;
    TrainTableWidget *m_writer = nullptr;
    QString m_placeholder;
    bool m_hasError = false;
    bool m_placeholderRich = false;

    SelectionPanel *m_selection = nullptr;
    const ConfigData *m_config = nullptr;

    // 日志总线：提示统一从这里出去，控制器不再自己声明 logMessage 信号。
    core::LogBus *m_log = nullptr;

    bool m_flowActive = false;
    bool m_detailMode = false;

    // refreshSelectedRows 的增量缓存：记录上一次应用选中态时的选中集合与
    // 行身份序列。两者都没变时跳过全表逐格写背景色/图标。
    QSet<core::TrainIdentifyKey> m_lastAppliedSelection;
    QVector<core::TrainIdentifyKey> m_lastAppliedRowKeys;
    bool m_hasAppliedSelection = false;

    std::function<QVector<bool>()> m_showTypes;
    std::function<bool()> m_grabActive;
    std::function<bool()> m_showPriceProvider;
};

} // namespace app

#endif // APP_UI_WIDGET_TRAINTABLECONTROLLER_H
