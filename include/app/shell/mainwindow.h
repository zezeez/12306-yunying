#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include "app/flows/flow_signals.h"
#include "app/controllers/querysessioncontroller.h"
#include "app/state/first_query_rtt.h"
#include "core/protocol/feedback.h"
#include "net/contracts/cdn_apply_result.h"
#include "net/contracts/cdn_dns_regions.h"
#include "core/notify/ticketed_notice.h"
#include "core/selection/selection_context.h"
#include "core/selection/analysis_batch.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/domain/station_directory.h"
#include "core/domain/passenger.h"
#include <QTableView>
#include <QStandardItemModel>
#include <QDialog>
#include <QLabel>
#include <QDate>
#include <QTextBrowser>
#include <QTableWidget>
#include <QMap>
#include <QStringList>
#include <QString>
#include <QProgressBar>
#include <QDateEdit>
#include <QElapsedTimer>
#include <QProgressDialog>
#include <QVector>
#include <functional>
// 具体对话框/图表/通知头只在 mainwindow.cpp 里出现：头文件只留指针，
// 避免主窗口头把整个 app 层的界面实现都拽进来。NTP 是值成员，仍需完整类型。
#include "lib/ntp/include/ntp.h"

class SettingDialog;
class FilterDialog;
class SellTimeQueryDialog;
class FrozenTrainDialog;
class BarChartView;
class LineChartView;
class NotifyManager;
class QAction;
class QTimer;
class QDockWidget;
class QSplitter;
class QToolButton;
class QWidget;

class AppConfig;
class ConfigData;
namespace net { class NetworkExecutor; }
class NetMetrics;
namespace core { class LogBus; class ConfigService; }
namespace app {
class AppController;
class AutoRefreshController;
class GrabBannerPresenter;
class ResultNoticeCenter;
class InlinePromptView;
class NotificationService;
class ToastPresenter;
}
class ISupportService;
class ILoginService;
class IPayService;
class IQueryService;
class IFrozenTrainService;
class ISaleTimeService;
class IPassengerService;
class IOrderFlowService;
class SelectionModel;
class SelectionPanel;
class LogDock;
class StatusBarPanel;
class UpgradeManager;

namespace app {
class CdnSettingsController;
class GrabController;
class MusicController;
class QueryPanel;
class TrainTableWidget;
class QueryPresenter;
class TrainTableController;
class UpdateFlow;
class StopStationFlow;
class SessionFlow;
class FlowView;
class SystemClock;
}

namespace Ui {
class MainWindow;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    // 配置由 main 取一次传进来，窗口与它的子组件共用同一份 ConfigData。
    explicit MainWindow(net::NetworkExecutor *executor, NetMetrics *metrics, core::LogBus *logBus, ISupportService *support, ILoginService *login, IPayService *pay, IQueryService *query, IOrderFlowService *orderFlow, const ConfigData *config,
                       core::ConfigService &configService, QWidget *parent = nullptr,
                       IFrozenTrainService *frozenTrains = nullptr,
                       ISaleTimeService *saleTime = nullptr,
                       IPassengerService *passenger = nullptr);
    ~MainWindow();
    void setUp();

    // 由组合根注入：把 CDN 配置投递到网络线程。界面不认识 NetworkStack 实体。
    // done 在网络线程触发，报告 CDN 配置应用的真实终态；控制器负责排回
    // 界面线程并发出 cdnApplyFinished。
    void setCdnConfigApplier(std::function<void(bool, int, QString,
        std::function<void(net::CdnApplyResult)>)> applier);

    // .3：匿名查询从关切到开时，由组合根投递一次匿名引导。
    void setAnonymousQueryBootstrapApplier(std::function<void()> applier);

    // 由组合根注入：把「测试节点」请求投递到网络线程，结果回调再投回界面线程。
    void setCdnTester(std::function<void(QString, std::function<void(QStringList, QStringList)>)> tester);

    // 由组合根注入「取消在途 CDN 探测」的窄接口。窗口析构时先调用它，
    // 在网络线程侧清掉探测回调，避免 delete mainWindow 之后网络线程仍持有
    // 指向本窗口的 std::function（NetworkStack 的 cancel 来得太晚）。
    void setCdnTestCanceller(std::function<void()> canceller);

    // 由组合根注入：把节点解析查询投递到网络线程，结果回调再投回界面线程。
    void setCdnDnsResolver(
        std::function<void(const net::CdnDnsQuery &, std::function<void(QStringList)>)> resolver);
    void setCdnDnsCanceller(std::function<void()> canceller);

    // 由组合根注入：把下拉框新增 IP 的地理位置查询投递到网络线程。
    void setCdnIpLocationResolver(std::function<void(
        const QStringList &, std::function<void(const QMap<QString, QString> &)>)> resolver);
    void setCdnIpLocationCanceller(std::function<void()> canceller);

    // 启动时（CDN 已开启）触发一次 DNS 解析；由组合根在启动完成后调用。
    // requestCdnDnsResolve 已无调用者（DNS 解析统一走设置页的
    // 「按地域获取节点」），相关死代码已删除。

    // 启动完成后为下拉框内尚未带位置的条目（含从 kCdnProxySelectedIp 恢复的
    // 首项）补查一次地理位置；由组合根在首帧之后调用。
    void requestCdnNodeLocations();

public slots:

protected:
    void resizeEvent(QResizeEvent *event);
    void closeEvent(QCloseEvent *event);
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void about();
    void onlineHelp();
    void queryTicket();
    void requestPaymentPage();
    // 抢票统一入口：先做站名/三字码校验，再进入 GrabController::toggle。
    void toggleGrabWithValidation();
    // 每秒刷新自动刷新行的倒计时/暂停原因。
    void updateRefreshHint();
    // 点击"停止查询"：作废在途结果并中止网络请求。
    void stopQuery();
    // 结果区顶部非模态确认/错误条，替代抢票场景下的阻塞式模态框。
    void showInlineConfirmation(const QString &title, const QString &question,
                                FlowPromptStyle style, const FlowConfirmation &onYes);
    void showInlineError(const QString &title, const QString &message,
                         bool terminalFlowFailure = false);
    void hideInlineError();
    void hideInlinePrompt();
    // 出票/候补成功：显示常驻成功横幅，直到手动关闭。
    void showTicketedBanner(const core::notify::TicketedNotice &notice);
    void hideTicketedBanner();
    // 待支付事实的持久化呈现与收起提醒后的紧凑入口。
    void showPendingOrderBanner(const QString &message, bool candidate);
    void updatePendingOrderUi();
    void clearPendingOrder();
    // 提交/候选中用户主动停止前的二次确认与中止提示。
    void requestStopGrab();
    void showAbortBanner();
    // 定时排队到点前的完整选择校验；条件/选择变更时作废旧确认。
    void invalidatePendingConfirmation();
    // 自动冻结车次的可见提示与解冻入口。
    void showFrozenTrainNotice(const QString &trainLabel, int seconds);
    // 用最近一次查询结果按最新筛选条件即时重算表格与筛选提示。
    void renderQueryResult(const core::TicketQueryResult &queryResult);
    // 车站目录为空/下载失败时按节流重试拉取。
    void retryStationDirectory();
    // 出票通知渠道投递失败在成功横幅追加可见提示与设置入口。
    void handleDeliveryResult(const QString &channel, bool success,
                              const QString &message, bool ticketed);

public:
    void createUiComponent();
    void createDockWidget();
    // 顶栏 + 查询条 + 左右分栏（结果表格 / 抢票清单）+ 底部日志。
    void createCentralWidget();
    void restoreUiState();
    // 把恢复出的几何钳制进可用工作区，避免多显示器/分辨率变化后出屏。
    void clampToScreen();
    void saveUiState();
    void restoreQueryConditionUi();
    void syncTime();          // 自动路径：受“同步服务器时间”开关控制
    void manualSyncTime();    // 用户显式点击“立即同步时间”：忽略开关
    void showStatusBarMessage(const QString &message);
    void formatOutput(const QString &output);
    void formatWithColorOutput(const QString &output, QColor color);
    // 非阻塞轻提示：普通信息不再用 QMessageBox::information 打断操作。
    void showToast(const core::FeedbackMessage &message);
    void showToastNow(const core::FeedbackMessage &message);
    // 刷新主区域抢票横幅：状态、轮次、下次刷新倒计时、已运行时长。
    void updateGrabBanner();
    void setStationNameCompleter(const StationDirectory &directory);
    bool hasStationNameCompleter();
    void updateNetQualityStatus(int ms);
    // 购票/候补流程是否正在跑（替代原先的 SessionData::runStatus 判断）。
    bool isTicketFlowBusy() const;
    void switchTableTicketShowType(bool showType);
    void switchTicketShowType();
    void connectServiceEvents();
    // 对话框只发"我选了什么"的信号，文案与标签由主窗口合成：打断对话框→主窗口的反向依赖。
    void connectDialogSignals();
    void updateLatencyChart(int d);
    // 把当前界面上的选择结果与配置快照打包给 core 的选择算法。
    core::SelectionContext buildSelectionContext();
    // update：版本解析与下载准备都在 app::UpdateFlow。

private:
    // 查询轮次进入超时/停止终态后的界面收口（协议状态已由控制器处理）。
    // 菜单与横幅共用一条支付查询入口，统一忙态/超时/提示。
    void launchPayQuery(bool candidate);
    void finishQueryAsTimedOut();
    // 自动拍结算后通知 GrabController 重排下一拍（完成驱动，不翻倍周期）。
    void noteGrabRoundFinished();
    // retry=true 是用户主动停查询（文案"查询已停止，点击重试"）；false 是
    // 抢票流程终止顺带作废查询轮，按钮应回到"查询"。
    void finishQueryAsStopped(bool retry);
    // 状态栏流程状态的唯一派生入口；所有入口只更新输入并调用 refreshFlowState。
    // 状态是枚举、不是翻译后的文本：文案与色调在同一处 switch 映射，改文案不影响配色。
    enum class FlowState {
        Idle,
        Querying,
        Grabbing,
        WaitingSale,
        PendingTicketPay,
        PendingCandidatePay,
        Failed,
    };
    FlowState deriveFlowState() const;
    void refreshFlowState();
    // 状态栏账号与 CDN 摘要。
    QString currentAccount() const;
    void refreshCdnStatus();
    // 打开独立的筛选条件对话框（结果区入口与“调整筛选”链接共用）。
    void showFilterDialog();

    // 组件与依赖只由窗口自己接线；外部只能通过上面的窄方法与之交互。
    // 车次表格（视图/模型/代理/右键菜单）统一由控制器持有，主窗口只摆放它的视图。
    app::TrainTableController *m_table = nullptr;
    // 选择区（四个对话框、tips 标签、SelectionModel 与推送联动）统一由它持有。
    SelectionPanel *m_selection = nullptr;
    // 查询条件行：站名解析、条件写回配置、清空已选车次的联动都在面板内部。
    app::QueryPanel *m_query = nullptr;
    // 左右分栏：左侧结果表格，右侧“抢票清单”；尺寸与折叠状态持久化。
    QSplitter *m_splitter = nullptr;
    QDockWidget *m_logDockWidget = nullptr;
    // 右侧“抢票清单”可折叠，折叠后仍可用 Ctrl+Enter 或菜单开始抢票。
    QWidget *m_listPanel = nullptr;
    QToolButton *m_listToggle = nullptr;
    // 窄窗折叠清单时顶栏仍提供主行动按钮，避免「开始抢票」消失。
    QPushButton *m_compactGrabPb = nullptr;
    // 顶栏容器：主题渐变变体经 headerGradient 动态属性切换其背景（QSS 属性选择器）。
    QWidget *m_topBar = nullptr;
    bool m_listForceExpanded = false;
    // 结果区头部：更新时刻与本轮查询序号，回答“数据是不是活的”。
    QLabel *m_resultSummary = nullptr;
    // 结果区底部提示：本轮结果被筛选条件过滤掉车次时常驻显示，提醒用户
    // “看到的不是全部车次”。由 present 的返回值（shownCount != totalCount）驱动显隐。
    QLabel *m_filterAppliedLabel = nullptr;
    // 出票成功常驻横幅：显示车次/日期/席别摘要与支付引导，直到手动关闭。
    QWidget *m_successBanner = nullptr;
    QLabel *m_successBannerLabel = nullptr;
    QLabel *m_notificationHintLabel = nullptr;  // 出票通知投递失败提示
    QStringList m_deliveryFailureTexts;         // 多渠道投递结果合并，不互相覆盖
    QStringList m_disabledChannelTexts;         // 未启用渠道的中性提示，多渠道合并
    QString m_successBannerBaseText;
    QPushButton *m_successBannerPayPb = nullptr;
    QPushButton *m_successBannerPaidPb = nullptr;
    QFrame *m_pendingOrderBar = nullptr;
    QLabel *m_pendingOrderLabel = nullptr;
    QFrame *m_abortBanner = nullptr;
    QFrame *m_frozenBanner = nullptr;
    QLabel *m_frozenBannerLabel = nullptr;
    // 结果区统一通知栈（优先级 + 最多 2 槽 + TTL），替代各横幅独立 show/hide。
    app::ResultNoticeCenter *m_noticeCenter = nullptr;
    QLabel *m_noticeOverflowLabel = nullptr;
    qint64 m_frozenNoticeExpiresAtMs = 0;
    qint64 m_frozenNoticeShownSeconds = -1;
    bool m_pendingOrder = false;
    bool m_pendingOrderCandidate = false;
    core::FailureCategory m_lastFailureCategory = core::FailureCategory::None;
    core::notify::TicketedKind m_lastTicketedKind = core::notify::TicketedKind::Order;
    // 筛选条件变更的 150ms 合并定时器：连续拖动只重过滤一次。
    QTimer *m_filterDebounceTimer = nullptr;
    QTimer *m_payPageTimer = nullptr;
    bool m_payQueryBusy = false;
    // 支付页查询轮次。超时即作废（0），迟到 paymentPageReady 不打开浏览器。
    quint64 m_payQueryRound = 0;
    // 抢票中关窗确认：确认“停止并退出”后置位，避免二次 closeEvent 重复弹框。
    // 四个高 churn 的界面职责已下沉到独立 presenter/controller：
    // 抢票横幅（单调计时）、非模态确认条、轻提示队列、自动刷新节拍。
    // MainWindow 只保留摆放控件与转发表态，不再持有它们的定时器/队列状态。
    app::GrabBannerPresenter *m_grabBannerPresenter = nullptr;
    app::InlinePromptView *m_inlinePromptView = nullptr;
    app::ToastPresenter *m_toastPresenter = nullptr;
    app::AutoRefreshController *m_autoRefresh = nullptr;
    // 查询轮次协议（claim / 代次 / 看门狗 / cancel）归 QuerySessionController；
    // 窗口只响应它的信号更新界面，不再持有定时器或协议状态。
    int m_queryCount = 0;
    bool m_grabPending = false;
    // 终态失败常驻标志；手动停止/新一轮抢票/用户关闭失败横幅时清除。
    bool m_flowFailure = false;
    // 区分自动刷新拍与手动查询，自动刷新不提交草稿、不清空结果表。
    bool m_autoRefreshQuery = false;
    // 区分抢票轮询发起的查询，被挡时不再误报「手动刷新已跳过」。
    bool m_grabPollQuery = false;
    // 最近一次查询结果，供筛选条件变更时即时重算。
    core::TicketQueryResult m_lastQueryResult;
    bool m_hasLastQueryResult = false;
    // 本轮是否由后台拍（自动刷新或抢票轮询）发起；终态据此唤醒完成驱动排程。
    bool m_lastRoundWasBackground = false;
    // 定时抢票优化的首查 RTT：按服务器维度独立维护近期成功请求均值，
    // 切换 CDN 节点/开关 CDN 时清空，不从时延折线图（时间段维度）读取。
    app::FirstQueryRttStore m_firstQueryRtt;
    // 窗口过窄时自动折叠右侧清单；m_listUserVisible 只表达用户偏好（也是持久化值），
    // 面板实际显隐始终由 syncListPanelVisibility 按“宽度 + 偏好”统一推导。
    bool m_listUserVisible = true;
    bool m_listAutoCollapsed = false;
    bool m_uiRestored = false;
    bool m_listCollapseToastShown = false;
    void syncListPanelVisibility(bool allowToast);
    // 按字体度量与查询条 sizeHint 推导紧凑阈值（缩放/翻译友好）。
    int compactWidthThreshold() const;
    // 运行日志的"用户偏好"，与 dock 的瞬时 isVisible 分开：
    // 历史实现曾用 visibilityChanged(false) 反推偏好，但最小化主窗口、拖动/拆装
    // dock 都会发出该信号，并非用户关闭意图；偏好只由显式用户动作改写（菜单、
    // 标题栏 X、dock 右键切换）并即时落盘。
    void setLogDockUserVisible(bool visible);
    bool m_logUserVisible = true;

    SettingDialog *settingDialog = nullptr;
    FilterDialog *filterDialog = nullptr;
    SellTimeQueryDialog *selltimeDialog = nullptr;
    FrozenTrainDialog *frozenTrainDialog = nullptr;

    QPushButton *grabTicketPb = nullptr;
    QPushButton *playMusicPb = nullptr;

    BarChartView *statChart = nullptr;
    LineChartView *delayChart = nullptr;

    Ntp ntp;  // Ntp网络时间同步
    // 系统时钟写入的唯一入口：偏差上限与审计日志都收在这里，窗口不再直接改钟。
    app::SystemClock *m_systemClock = nullptr;

    // 备注列（预订按钮）的绘制代理：单元格用样式画按钮，不再每行创建一个 QPushButton。
    app::QueryPresenter *m_presenter = nullptr;
    // 换站/换日期后下一轮查询允许补查经停站的一次性标志。冻结查询时读取并清零，
    // 随 AnalysisRequest 进网络线程，由 buildFlowCommands 决定是否真的补查。
    bool m_requeryMidStation = true;

    // 单例只在构造时取一次，之后一律走成员：调用点短了，替换成注入时也只改这两行。
    net::NetworkExecutor *m_executor = nullptr;
    NetMetrics *m_metrics = nullptr;
    core::LogBus *m_logBus = nullptr;
    ISupportService *m_supportService = nullptr;
    ILoginService *m_loginService = nullptr;
    IPayService *m_payService = nullptr;
    IQueryService *m_queryService = nullptr;
    QAction *m_clearConfigAction = nullptr;
    // 本轮已执行「清除配置」：退出时不再把当前窗口/日志/自动刷新等 UI 偏好写回，
    // 否则重启后这些键会带着旧状态复活，用户会觉得清除没生效。
    bool m_configCleared = false;
    IFrozenTrainService *m_frozenTrainService = nullptr;
    ISaleTimeService *m_saleTimeService = nullptr;
    IPassengerService *m_passengerService = nullptr;
    IOrderFlowService *m_orderFlow = nullptr;
    LogDock *m_logDock = nullptr;
    app::NotificationService *m_notifications = nullptr;
    app::AppController *m_appController = nullptr;
    StatusBarPanel *m_statusPanel = nullptr;
    app::GrabController *m_grab = nullptr;
    app::MusicController *m_music = nullptr;
    // 同一事件循环内多次选择变化合并成一次投递，避免逐条名单刷新刷出大量 post。
    // 车站目录由站点数据解析，UI 不再读 SessionData。
    // 乘车人完整资料不再镜像：网络侧 sessionData 是唯一权威，界面只展示姓名列表。
    StationDirectory m_stationDir;
    QElapsedTimer m_stationDirRetryClock;
    // 冻结车次不在这里镜像：网络线程的 FrozenTrain 是唯一权威，
    // 查询轮次的代次/单飞状态由独立控制器持有，窗口只读它的 generation；
    // 迟到结果仍由 presenter 按代次丢弃。
    app::QuerySessionController m_querySession;
    const ConfigData *m_config;
    core::ConfigService &m_configService;
    // CDN 编排（读配置、跨线程回调、退订）归控制器；窗口只转发组合根注入与结果。
    app::CdnSettingsController *m_cdnController = nullptr;
    // .3：组合根注入的一次性匿名引导，设置页只发意图。
    std::function<void()> m_anonymousQueryBootstrapApplier;

    app::FlowView *m_flowView = nullptr;  // 所有 flow 的对话框/样式渲染出口
    UpgradeManager *m_upgrade = nullptr;  // 真正下载与安装更新包的 view 侧对象
    app::UpdateFlow *m_update = nullptr;  // 版本更新状态机
    app::StopStationFlow *m_stopStations = nullptr;  // 停靠站查询与弹窗
    app::SessionFlow *m_session = nullptr;           // 登录态与登录页切换
    NotifyManager *notifyMng = nullptr; // 消息通知管理器

    // 余票/票价是纯界面显示状态：不从配置模型读写，由本窗口持有并注入各控制器。
    bool m_showTicketPrice = false;
};

#endif // MAINWINDOW_H
