#ifndef APP_UI_WIDGET_QUERYPANEL_H
#define APP_UI_WIDGET_QUERYPANEL_H

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QDate>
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
class QPushButton;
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
    QueryPanel(ConfigData *config, StationDirectory *directory, core::LogBus *log,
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
    // true 表示抓票流程进行中：查询条件与切换按钮一并禁用。
    void setFlowBusy(bool busy);
    void setShowPriceLabel(bool showPrice);

signals:
    void queryRequested();
    void showTypeToggled();
    // 出发站/到达站/日期发生变化：主窗口据此清空已选车次并重新查询中间站。
    void selectionChanged();

private slots:
    void onFromEdited();
    void onToEdited();
    void onDateChanged(const QDate &date);
    void onSwapClicked();

private:
    ConfigData *m_config = nullptr;
    core::ConfigService &m_configService;
    StationDirectory *m_directory = nullptr;
    QWidget *m_widget = nullptr;
    QHBoxLayout *m_row = nullptr;
    CompleteEdit *m_fromLe = nullptr;
    CompleteEdit *m_toLe = nullptr;
    QPushButton *m_swapPb = nullptr;
    QPushButton *m_queryPb = nullptr;
    QPushButton *m_showTypePb = nullptr;
    QDateEdit *m_dateDe = nullptr;
    QString m_lastFromCode;
    QString m_lastToCode;

    // 日志总线：提示统一从这里出去，面板不再自己声明 logMessage 信号。
    core::LogBus *m_log = nullptr;

    // 一次构建、三处共享：补全器不再各自持有固定宽表。
    // 非 const 是为了在使用次数变化时就地刷新权重，不重建 key 排序。
    std::shared_ptr<StationCompletionIndex> m_completionIndex;
    std::unique_ptr<StationUsageStore> m_usageStore;

    // 统一出口：日志总线可能没注入（例如不关心提示的测试），此时静默丢弃。
    void postLog(const QString &message) const;
};

} // namespace app

#endif // APP_UI_WIDGET_QUERYPANEL_H
