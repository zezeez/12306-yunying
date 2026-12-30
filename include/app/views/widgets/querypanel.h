#ifndef APP_UI_WIDGET_QUERYPANEL_H
#define APP_UI_WIDGET_QUERYPANEL_H

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QDate>
#include <QList>
#include <QMap>
#include <memory>

#include "app/presentation/station_completion_index.h"
#include "app/presentation/station_usage_store.h"
#include "core/domain/station_directory.h"

class ConfigData;
class CompleteEdit;
class InputCompleter;
// StationUsageStore 必须在这里是完整类型：m_usageStore 是 unique_ptr，
// 而 Qt 6 的 moc 会为 Q_OBJECT 类生成 QMetaType 接口，其中的 dtor 会实例化
// QueryPanel 的析构函数 -> unique_ptr 的 default_delete 需要 sizeof(T)。
// 只放前向声明会在 moc_querypanel.cpp 里报 "invalid application of sizeof to
// incomplete type"。
class QDateEdit;
class QHBoxLayout;
class QVBoxLayout;
class QButtonGroup;
class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QMenu;
class QPushButton;
class QToolButton;
class QWidget;
namespace core { class LogBus; class ConfigService; }

namespace app {

// 车票查询条件那一行：出发站、到达站、换站、日期、查询、余票/票价切换。
//
// 站名到三字码的解析、条件写回配置、以及"条件变了要清空已选车次"的判定都收在这里，
// 主窗口只接 queryRequested() 去发网络请求。补全器由 installCompleters() 注入，
// 面板本身不认识网络层：日志与命令都由主窗口转发。
class QueryPanel : public QObject
{
    Q_OBJECT

public:
    // log 是日志总线：面板不再自己声明 logMessage 信号，站名解析失败的提示
    // 统一走 core::LogBus，日志只有一个出口（见 ARCHITECTURE.md）。
    QueryPanel(const ConfigData *config, StationDirectory *directory, core::LogBus *log,
               core::ConfigService &configService, QWidget *parent = nullptr);

    QWidget *widget() const { return m_widget; }
    // 过渡期把"试听音乐""开始"这类不属于查询条件的按钮接到同一行。
    void appendWidget(QWidget *w);

    // 三个站名补全器共用同一份索引与样式，调用方不必重复三遍。
    InputCompleter *createCompleter(QObject *parent);
    void installCompleters(const StationDirectory &dir);
    bool hasCompleter() const;
    // 选中候选后记录使用次数，并刷新共享索引的权重。
    void recordStationUsage(const QByteArray &stationName);

    void restoreFromConfig();
    // 查询/抢票前强制提交编辑框中尚未 editingFinished 的站名，返回两站是否
    // 都已解析成功（码非空；目录未就绪时不算错误）。避免按旧站名执行。
    bool commitStationEdits();
    // 查询、F5、Ctrl+Enter、抢票、候补的统一入口：提交编辑 + 校验出发/到达站
    // 以及三字码是否已就绪；失败时就地显示可见错误并返回 false。
    bool prepareQueryCondition(bool commitEdits = true);
    // 出发/到达站输入框或补全弹层是否处于编辑中（自动刷新跳过本拍）。
    bool isEditingStation() const;
    // M9：输入框文本与已提交模型不一致，或仍有未解决的站名校验错误时为真。
    bool hasUncommittedStationDraft() const;
    // 站名目录异步就绪后重解析两站三字码并清除"目录未就绪"类旧提示。
    void refreshStationCodesFromDirectory();
    // true 表示抓票流程进行中：查询条件与切换按钮一并禁用。
    void setFlowBusy(bool busy);
    // 查询请求在途：条件区禁用，查询按钮转为“停止查询”且保持可用；
    // 回包或失败后恢复。retry=true 时按钮显示“重试”，提示上一轮未成功。
    void setQueryBusy(bool busy);
    // 抢票轮询中的查询按钮：不可点、不显示"停止查询"，避免误点中止单轮。
    void setGrabPolling(bool polling);
    void setQueryRetry(bool retry);
    void setShowPriceLabel(bool showPrice);
    // Ctrl+F：把焦点移到出发站并全选，便于直接重输站名。
    void focusFromStation();
    // 就地校验：红字提示 + 对应输入框的 error 属性，不再只写日志。
    // focusField=true（手动提交路径）时把焦点移到出错控件并发简短 Toast 请求；
    // editingFinished / 自动刷新路径保持 false，避免边输入边抢焦点。
    void showValidationError(const QString &message, QWidget *field = nullptr,
                             bool focusField = false);
    void clearValidationError();
    // L3：仅当错误属于指定字段时清除，避免改日期或提交另一站清掉无效文本的红框。
    void clearValidationErrorFor(QWidget *field);
    // 自动刷新：开关与间隔由主窗口持久化，面板只负责呈现与发意图。
    void setAutoRefresh(bool enabled, int seconds);
    bool autoRefreshEnabled() const { return m_autoRefreshEnabled; }
    int autoRefreshSeconds() const { return m_autoRefreshSeconds; }
    // 下一拍倒计时/暂停原因：让自动刷新不再是个"黑盒开关"。
    void setRefreshHint(const QString &text);
    // 窄窗口：把显示/刷新/扩展控件收进"更多"菜单，保住车站输入与查询按钮。
    void setCompact(bool compact);

signals:
    void queryRequested();
    // 查询在途时点击同一按钮 = 停止本轮（不推进业务代次之外的新请求）。
    void queryStopRequested();
    void showTypeToggled();
    // 自动刷新开关/间隔变化：主窗口据此启动或停止定时器。
    void autoRefreshChanged(bool enabled, int seconds);
    // 出发站/到达站/日期发生变化：主窗口据此清空已选车次并重新查询中间站。
    void selectionChanged();
    // M10：车站目录就绪补齐三字码，仅刷新派生码，不得触发清表。
    void codesResolved();
    // 手动提交校验失败时请求一条简短 Toast（主窗口统一负责 Toast 呈现与队列）。
    void validationToastRequested(const QString &message);

private slots:
    void onFromEdited();
    void onToEdited();
    void onDateChanged(const QDate &date);
    void onSwapClicked();
    void onStudentToggled(bool checked);

private:
    // 站点三字码唯一变更入口：经 ConfigService 写入派生状态并同步缓存，
    // 返回是否相对上一次已发事实发生变化；所有调用点共用此口径，
    // 避免异步补齐后缓存漂移导致重复 selectionChanged 清空结果。
    bool updateStationCodes(const QString &fromCode, const QString &toCode);
    void syncDateChips(const QDate &date);
    void refreshQueryButtonAppearance();
    void syncMoreMenuFromState();
    // 勾选学生票但乘车日期不在寒暑假窗口时提示一次，避免每次刷新刷屏。
    void checkStudentDateWindow();

    const ConfigData *m_config = nullptr;
    core::ConfigService &m_configService;
    StationDirectory *m_directory = nullptr;
    QWidget *m_widget = nullptr;
    QVBoxLayout *m_outer = nullptr;
    QHBoxLayout *m_row = nullptr;
    QLabel *m_errorLabel = nullptr;
    QWidget *m_errorField = nullptr;
    CompleteEdit *m_fromLe = nullptr;
    CompleteEdit *m_toLe = nullptr;
    QPushButton *m_swapPb = nullptr;
    QCheckBox *m_studentCb = nullptr;
    QPushButton *m_queryPb = nullptr;
    QPushButton *m_showTypePb = nullptr;
    QPushButton *m_autoRefreshPb = nullptr;
    QComboBox *m_refreshIntervalCb = nullptr;
    QLabel *m_refreshHint = nullptr;
    QToolButton *m_morePb = nullptr;
    QMenu *m_moreMenu = nullptr;
    QAction *m_autoRefreshAction = nullptr;
    QAction *m_showPriceAction = nullptr;
    QAction *m_refreshStatusAction = nullptr;
    QList<QAction *> m_refreshIntervalActions;
    bool m_compact = false;
    bool m_autoRefreshEnabled = false;
    int m_autoRefreshSeconds = 15;
    QPushButton *m_todayPb = nullptr;
    QPushButton *m_tomorrowPb = nullptr;
    QPushButton *m_afterPb = nullptr;
    QButtonGroup *m_dateGroup = nullptr;
    QDateEdit *m_dateDe = nullptr;
    // 追加到同一行的外部按钮（如“起售查询”）：流程运行时一并禁用。
    QList<QWidget *> m_extraWidgets;
    // 收纳进“更多 ▾”菜单的扩展控件代理动作（如“起售查询”），与控件启用态同步。
    QMap<QWidget *, QAction *> m_extraWidgetActions;
    bool m_extraMenuSeparatorAdded = false;
    QString m_lastFromCode;
    QString m_lastToCode;
    bool m_flowBusy = false;
    bool m_queryBusy = false;
    bool m_queryRetry = false;
    bool m_grabPolling = false;
    bool m_studentDateWarningShown = false;

    // 日志总线：提示统一从这里出去，面板不再自己声明 logMessage 信号。
    core::LogBus *m_log = nullptr;

    // 一次构建、三处共享：补全器不再各自持有固定宽表。
    // 非 const 是为了在使用次数变化时就地刷新权重，不重建 key 排序。
    std::shared_ptr<StationCompletionIndex> m_completionIndex;
    std::unique_ptr<StationUsageStore> m_usageStore;

    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;
    void updateControlEnabled();
    void repolish(QWidget *widget);
};

} // namespace app

#endif // APP_UI_WIDGET_QUERYPANEL_H
