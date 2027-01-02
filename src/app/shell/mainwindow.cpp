#include "app/shell/mainwindow.h"
#include "app/services/layout_metrics.h"
#include "app/shell/result_noticecenter.h"
#include "app/shell/mainwindow_parts.h"
#include "app/charts/barchart.h"
#include "app/charts/linechart.h"
#include "app/views/dialogs/settingdialog.h"
#include "app/views/dialogs/filterdialog.h"
#include "app/views/dialogs/selltimequerydialog.h"
#include "app/views/dialogs/frozentraindialog.h"
#include "lib/ntp/include/ntp.h"
#include "lib/qt-notify/notifymanager.h"
#include "app/state/selectionmodel.h"
#include "app/views/widgets/querypanel.h"
#include "app/presentation/querypresenter.h"
#include "app/views/widgets/selectionpanel.h"
#include "app/presentation/traintablecontroller.h"
#include "app/flows/updateflow.h"
#include "app/flows/stopstationflow.h"
#include "app/flows/sessionflow.h"
#include "app/views/flowview.h"
#include "app/services/upgrademanager.h"
#include "app/services/systemclock.h"
#include "app/services/theme.h"
#include "app/presentation/grabcontroller.h"
#include "app/presentation/musiccontroller.h"
#include "app/controllers/cdnsettingscontroller.h"
#include "app/controllers/queryrequestbuilder.h"
#include "app/views/dialogs/passengerdialog.h"
#include "app/views/dialogs/trainnodialog.h"
#include "app/views/dialogs/seattypedialog.h"
#include "app/views/dialogs/seatdialog.h"
#include "core/config/config_keys.h"
#include "core/config/config_store.h"
#include "core/domain/literals.h"
#include "core/domain/submit_draft.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_description.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "app/views/widgets/completeredit.h"
#include "app/shell/appcontroller.h"

#include "app/services/notificationservice.h"
#include "net/transport/networkexecutor.h"
#include "net/common/netmetrics.h"
#include "core/log/log_bus.h"
#include "core/protocol/http_reply.h"
#include "net/contracts/isupportservice.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/ipassengerservice.h"
#include "net/contracts/iorderflowservice.h"
#include "app/presentation/analysismessages.h"
#include "core/protocol/traininfoparser.h"
#include <QDebug>
#include <QCompleter>
#include <QLabel>
#include <QAbstractAnimation>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QDialog>
#include <QMessageBox>
#include <QDateEdit>
#include <QDate>
#include <QDateTime>
#include <QTime>
#include <QTableView>
#include <QTableWidget>
#include <QPushButton>
#include <QDockWidget>
#include <QSplitter>
#include <QToolButton>
#include <QSignalBlocker>
#include <QFrame>
#include <QHeaderView>
#include <QKeySequence>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonArray>
#include <QJsonObject>
#include <QCloseEvent>
#include <QEvent>
#include <QMouseEvent>
#include <QSplitterHandle>
#include <QApplication>
#include <QGuiApplication>
#include <QMenuBar>
#include <QStatusBar>
#include <QScreen>
#include "core/selection/analysis.h"
#include <QTableWidget>
#include <QCheckBox>
#include <QGroupBox>
#include <QListWidget>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QDesktopServices>
#include "app/views/delegates/buttondelegate.h"
#include "app/views/widgets/traintablewidget.h"
#include "core/selection/train_row.h"
#include <QTimer>
#include <QStandardItemModel>
#include <QStyle>
#include <QMenu>
#include <QAction>
#include "app/views/delegates/icondelegate.h"
#include "app/views/widgets/logdock.h"
#include "app/views/widgets/statusbarpanel.h"
#include "version.h"

using namespace Qt;


MainWindow::MainWindow(net::NetworkExecutor *executor, NetMetrics *metrics, core::LogBus *logBus,
                       ISupportService *support, ILoginService *login, IPayService *pay,
                       IQueryService *query, IOrderFlowService *orderFlow, const ConfigData *config,
                       core::ConfigService &configService, QWidget *parent,
                       IFrozenTrainService *frozenTrains, ISaleTimeService *saleTime,
                       IPassengerService *passenger)
    : QMainWindow(parent)
    , m_executor(executor)
    , m_metrics(metrics)
    , m_logBus(logBus)
    , m_supportService(support)
    , m_loginService(login)
    , m_payService(pay)
    , m_queryService(query)
    , m_frozenTrainService(frozenTrains)
    , m_saleTimeService(saleTime)
    , m_passengerService(passenger)
    , m_orderFlow(orderFlow)
    , m_config(config)
    , m_configService(configService)
{
    // 原 mainwindow.ui 只承担窗口标题与 objectName；删除失真 .ui 后在代码里显式设置，
    // 实际标题由 appruntime 追加版本号覆盖。
    setObjectName(QStringLiteral("MainWindow"));
    setWindowTitle(tr("云映 12306"));

    // 所有 flow 的渲染出口：登录页与各类对话框只在这里构造。
    m_flowView = new app::FlowView(executor, login, config, configService, this, this);

    ntp.setLogBus(m_logBus);
    // 改钟只走 app::SystemClock：偏差上限与审计日志都在那里判定，
    // 窗口不再收到应答就直接写系统时钟。
    m_systemClock = new app::SystemClock(m_logBus, this);
    connect(&ntp, &Ntp::timeToSet, this,
            [this](const QDateTime &correctTime, core::ClockSyncMode mode) {
                if (m_systemClock->applyServerTime(correctTime, mode)) {
                    showStatusBarMessage(tr("系统时间已校准"));
                }
            });

    // 查询条件行自建控件；条件变化只在面板内部判定。
    m_query = new app::QueryPanel(m_config, &m_stationDir, m_logBus, m_configService, this);
    connect(m_query, &app::QueryPanel::queryRequested, this, &MainWindow::queryTicket);
    connect(m_query, &app::QueryPanel::queryStopRequested, this, &MainWindow::stopQuery);
    connect(m_query, &app::QueryPanel::showTypeToggled, this, &MainWindow::switchTicketShowType);
    connect(m_query, &app::QueryPanel::validationToastRequested, this,
            [this](const QString &message) {
        showToast({message, core::FeedbackSeverity::Warning, false});
    });
    // 自动刷新只发"该查了"的意图：由 queryTicket 统一判定忙态并决定是否发起，
    // 抢票轮询与手动查询共用一条路径，不在这里另开一条网络请求。
    m_autoRefresh = new app::AutoRefreshController(this);
    // 忙态实时读取，查询结束提示立即恢复，不再依赖 push 漏调。
    m_autoRefresh->setStateProvider(
        [this]() { return m_grab != nullptr && m_grab->isActive(); },
        [this]() { return m_querySession.roundActive(); });
    connect(m_autoRefresh, &app::AutoRefreshController::refreshDue, this, [this]() {
        // 用户正在编辑站名或补全弹层可见时跳过本拍，不打断输入；
        // 其余自动刷新按已提交条件走 queryTicket()，不抢焦点、不清空结果。
        if (!isTicketFlowBusy() && (m_grab == nullptr || !m_grab->isActive())
            && m_query != nullptr && m_query->autoRefreshEnabled()
            && !m_query->isEditingStation()) {
            m_autoRefreshQuery = true;
            queryTicket();
            m_autoRefreshQuery = false;
        }
    });
    connect(m_autoRefresh, &app::AutoRefreshController::hintTextChanged, this,
            [this](const QString &text) {
                if (m_query != nullptr) {
                    m_query->setRefreshHint(text);
                }
            });
    connect(m_query, &app::QueryPanel::autoRefreshChanged, m_autoRefresh,
            &app::AutoRefreshController::configure);
    connect(m_query, &app::QueryPanel::selectionChanged, this, [this]() {
        // 查询条件变更时作废挂起的抢票确认，避免按未确认的新条件启动。
        invalidatePendingConfirmation();
        // 换站/换日期由选择服务显式清空右侧选择、车次映射与可选集合，
        // 并广播 selectionChanged；对话框按快照重绘，不再依赖列表计数信号。
        if (m_selection != nullptr) {
            m_selection->clearForQueryChange();
            // 学生票开关切换后即时刷新乘车人弹窗内的票种/人数限制提示。
            m_selection->passengerDialog()->refreshHints();
        }
        // 表格与可选车次必须同源：选择模型清空后若表格还留着上一批车次，
        // 就会出现"表格有数据、未选中车次列表却是空的"这种错位。两边一起清。
        if (m_table != nullptr) {
            m_table->clearRows();
            m_table->setPlaceholder(tr("查询条件已变更，请重新查询"));
        }
        // 清表时同步重置表头摘要、筛选提示与重试按钮，避免旧结果残留。
        if (m_resultSummary != nullptr) {
            m_resultSummary->setText(tr("尚未查询"));
        }
        if (m_filterAppliedLabel != nullptr) {
            m_filterAppliedLabel->hide();
        }
        if (m_query != nullptr) {
            m_query->setQueryRetry(false);
        }
        // 换站/换日期：下一轮查询允许补查经停站（一次性，冻结查询时消费）。
        m_requeryMidStation = true;
    });

    // 主行动按钮属于右侧“抢票清单”，不再混进查询条件行。
    playMusicPb = new QPushButton;
    playMusicPb->setText(tr("试听音乐"));
    playMusicPb->setToolTip(tr("试听抢票提示音"));
    grabTicketPb = new QPushButton;
    grabTicketPb->setText(tr("开始抢票"));
    grabTicketPb->setObjectName(QStringLiteral("primaryButton"));
    grabTicketPb->setMinimumHeight(app::ui::kGrabButtonMinHeight);
    grabTicketPb->setToolTip(tr("开始/停止抢票（Ctrl+Enter）"));

    // 筛选条件从一般设置独立成单独对话框，入口位于余票结果标题行。
    filterDialog = new FilterDialog(m_configService, m_config, this);

    // 表格视图、模型、代理与右键菜单都归 TrainTableController，主窗口只摆放视图。
    m_selection = new SelectionPanel(m_executor, m_queryService, m_passengerService, m_orderFlow, m_config, m_configService, this, this);
    m_table = new app::TrainTableController(m_selection, m_config, m_logBus, this);
    m_table->setShowTypesProvider([this]() {
        return filterDialog != nullptr ? filterDialog->visibleTrainTypes() : QVector<bool>();
    });
    m_table->setGrabActiveChecker([this]() { return m_grab != nullptr && m_grab->isActive(); });
    m_table->setShowPriceProvider([this]() { return m_showTicketPrice; });
    connect(m_table, &app::TrainTableController::rowWarning, this, [this](const QString &message) {
        showToast({message, core::FeedbackSeverity::Warning, false});
        statusBar()->showMessage(message, 8000);
    });
    connect(m_table, &app::TrainTableController::filterAdjustRequested,
            this, &MainWindow::showFilterDialog);
    m_stopStations = new app::StopStationFlow(m_executor, m_queryService, m_config, this);
    m_stopStations->setSelectionReader([this]() { return m_table->selectedStopStationArgs(); });
    m_table->setStopStationBusyChecker([this]() {
        return m_stopStations != nullptr && m_stopStations->isBusy();
    });
    connect(m_table, &app::TrainTableController::stopStationRequested,
            m_stopStations, &app::StopStationFlow::querySelected);
    connect(m_stopStations, &app::StopStationFlow::stopStationResultReady,
            m_flowView, &app::FlowView::showStopStationTable);
    // 停靠站查询的四类静默路径与网络失败都给出非模态反馈。
    // 辅助功能失败不进结果区横幅，用 toast + 状态栏即可；忙态只在状态栏提示。
    connect(m_stopStations, &app::StopStationFlow::failure, this, [this](const QString &reason) {
        // 停靠站查询失败升 Warning 并延长状态栏提示，不再 4 秒 Info 消失无重试。
        showToast({reason, core::FeedbackSeverity::Warning, false});
        statusBar()->showMessage(reason, 15000);
    });
    connect(m_stopStations, &app::StopStationFlow::busyNotice, this, [this](const QString &reason) {
        showToast({reason, core::FeedbackSeverity::Info, false});
        statusBar()->showMessage(reason, 5000);
    });
    connect(m_stopStations, &app::StopStationFlow::queryBusyChanged, this, [this](bool busy) {
        statusBar()->showMessage(busy ? tr("正在查询停靠站…") : tr("准备就绪"));
    });

    // 查询结果分派器：解析/分析/提交草稿都在这里，窗口只接收“该渲染什么”。
    m_presenter = new app::QueryPresenter(m_executor, m_queryService, m_orderFlow, m_config,
                                         m_selection->selection(), m_logBus, this);

    // 查询轮次协议整体交给控制器：占位/代次/看门狗/cancel 都在它内部闭环。
    // 占位由控制器自己的原子量完成，GUI 不再直调 net 层对象；
    // 只保留 cancel（投递网络线程）与 presenter 代次登记两个窄回调。
    m_querySession.setCancel([this]() {
        m_executor->post([service = m_queryService]() { service->cancelTicketQuery(); });
    });
    m_querySession.setGenSink([this](quint64 generation) {
        if (m_presenter != nullptr) {
            m_presenter->setAnalysisGeneration(generation);
        }
        if (m_autoRefresh != nullptr) {
            m_autoRefresh->setBusyState(m_grab != nullptr && m_grab->isActive(), true);
        }
    });
    // 看门狗到期 / 用户停止的代次与 cancel 已由控制器完成，窗口只落 UI 提示。
    connect(&m_querySession, &app::QuerySessionController::watchdogTimedOut,
            this, [this]() { finishQueryAsTimedOut(); });
    connect(&m_querySession, &app::QuerySessionController::roundStopped,
            this, [this](bool retry) { finishQueryAsStopped(retry); });

    // CDN 编排控制器：窗口只把组合根注入转交它，并把探测结果转发给设置页。
    m_cdnController = new app::CdnSettingsController(&m_configService, this);
    connect(m_cdnController, &app::CdnSettingsController::testFinished,
            this, [this](const QStringList &available, const QStringList &rejected) {
                if (settingDialog != nullptr) {
                    settingDialog->showCdnTestResult(available, rejected);
                }
            });
    connect(m_cdnController, &app::CdnSettingsController::dnsAddressesReady,
            this, [this](const QStringList &addresses) {
                if (settingDialog != nullptr) {
                    settingDialog->appendCdnDnsAddresses(addresses);
                }
            });
    connect(m_cdnController, &app::CdnSettingsController::ipLocationReady,
            this, [this](const QMap<QString, QString> &locations) {
                if (settingDialog != nullptr) {
                    settingDialog->updateCdnIpLocation(locations);
                }
            });
    // 配置应用的真实终态回传到设置页（Disabled/解析错误/探测失败/
    // 探测通过待就绪/已生效/启动失败）。
    connect(m_cdnController, &app::CdnSettingsController::cdnApplyFinished,
            this, [this](const net::CdnApplyResult &result) {
                if (settingDialog != nullptr) {
                    settingDialog->showCdnApplyResult(result);
                }
            });

    // 停止请求只表达「该停了」：调幂等的 stopGrab()，不走 toggle()。
    // toggle() 是界面入口，会按当前状态决定启动还是停止——用它来表达
    // 「停止」就等于把意图交给接收方去猜。
    m_presenter->setGrabStopRequest([this]() { if (m_grab != nullptr) { m_grab->stopGrab(); } });
    m_presenter->setTrainAutoAddFilter([this](const QString &startTime) { return m_table->canAddNewTrain(startTime); });
    // 控件读写留在 SelectionPanel：presenter 只拿到这两个渲染窄回调。
    // 选座/车次号映射不再经回调回读——它们在 buildSelectionContext() 里随
    // 查询冻结进 AnalysisRequest，由网络线程直接组装下单命令。
    m_presenter->setTrainExistsChecker([this](const core::TrainIdentifyKey &key) { return m_selection->hasTrain(key); });
    m_presenter->setTrainAutoAdder([this](const core::TrainChoice &choice) {
        m_selection->autoAddTrain(choice);
    });
    connect(m_presenter, &app::QueryPresenter::clearRowsRequested, this, [this]() {
        m_table->clearRows();
        // 零结果也是正常终态：显式切换到空结果占位与摘要，不能停在"正在查询…"。
        m_table->setPlaceholder(tr("该区间暂无车次，试试相邻日期或车站"));
        if (m_resultSummary != nullptr) {
            m_resultSummary->setText(tr("共查询到 0 趟车次"));
        }
        // 清行（零结果等）时收起上一轮的筛选提示，避免旧提示残留。
        if (m_filterAppliedLabel != nullptr) {
            m_filterAppliedLabel->hide();
        }
    });
    connect(m_presenter, &app::QueryPresenter::rowsReady, this,
            [this](const core::TicketQueryResult &queryResult) {
                // 让出一次事件循环：先更新查询计数，再渲染整张表。
                // present() 返回展示/过滤统计与已启用条件，统一驱动摘要与筛选提示。
                QTimer::singleShot(0, m_table, [this, queryResult]() {
                    m_lastQueryResult = queryResult;
                    m_hasLastQueryResult = true;
                    renderQueryResult(queryResult);
                    ++m_queryCount;
                });
                // 清忙态/停看门狗不在这里做：交给唯一的 querySettled 终态处理器，
                // 这样零结果、下单成功丢弃等路径也能收口。
            });
    // 唯一终态：有结果、零结果、下单成功后丢弃都会走到这里，统一清忙态。
    // 迟到回包（代次过期）在 presenter 里已被丢弃，不会提前解锁下一轮。
    connect(m_presenter, &app::QueryPresenter::querySettled, this, [this]() {
        // 定时抢票提前首查：把「尚未开售」事实交给控制器，决定是否立即补查一次。
        if (m_grab != nullptr) {
            m_grab->noteEarlyQueryNotOnSale(m_presenter->lastAnalysisNotOnSale());
        }
        // 正常终态：停看门狗，不推进代次（这一代的回包已被 presenter 接受）。
        noteGrabRoundFinished();
        m_querySession.settle();
        if (m_query != nullptr) {
            m_query->setQueryRetry(false);
            m_query->setQueryBusy(false);
            m_query->clearValidationError();
        }
        refreshFlowState();
    });
    selltimeDialog = new SellTimeQueryDialog(m_executor, m_saleTimeService, m_config, this);
    frozenTrainDialog = new FrozenTrainDialog(m_executor, m_frozenTrainService, this);
    selltimeDialog->setStationCodeResolver([this](const QString &name) {
        return m_stationDir.codeByName.value(name);
    });

    statChart = new BarChartView(this);
    delayChart = new LineChartView(this);
    delayChart->setBucketMode(LineChartView::BucketMode::Time30Min);
    delayChart->setTitle(_("平均请求时延统计"));
    delayChart->setXSeriesTitle(_("过去 4 小时"));
    delayChart->setYSeriesTitle(_("ms"));

    notifyMng = new NotifyManager(this);
    notifyMng->setCloseMode(ECLOSEMANUAL);

    // 收敛：选座快照与车次号映射在 buildSelectionContext() 里随查询冻结，
    // presenter 不再需要回读界面的窄回调。

    // FlowView 把抢票确认/运行期错误转成结果区非模态条；版本信息等阻断性
    // 决策仍走它内部的模态框。
    connect(m_flowView, &app::FlowView::inlineConfirmationRequested,
            this, &MainWindow::showInlineConfirmation);
    connect(m_flowView, &app::FlowView::inlineErrorRequested, this,
            [this](const QString &title, const QString &message) {
                showInlineError(title, message);
            });

    m_upgrade = new UpgradeManager(m_executor, m_supportService, m_logBus, this);
    m_update = new app::UpdateFlow(m_upgrade, this);
    connect(m_update, &app::UpdateFlow::confirmationRequested,
            m_flowView, &app::FlowView::showConfirmation);
    connect(m_update, &app::UpdateFlow::errorOccurred,
            m_flowView, &app::FlowView::showError);
    // 状态面板必须先于任何捕获它的 lambda 构造。旧顺序里
    // m_session 的 loginStateChanged 回调捕获了尚未初始化的 m_statusPanel，
    // 登录状态在两者之间到达即为空指针解引用。
    m_statusPanel = new StatusBarPanel(statusBar(), this);
    // 登录态与登录页切换：网络信号与状态迁移在 flow 里，控件在 FlowView 里。
    m_session = new app::SessionFlow(m_executor, m_loginService, this);
    m_session->setGrabActiveChecker([this]() { return m_grab != nullptr && m_grab->isActive(); });
    connect(m_session, &app::SessionFlow::loginStateChanged, this, [this](bool isLogin) {
        // 扫码/短信路径可能没有 userName，取实际有值的字段。
        m_statusPanel->setLoginState(isLogin, isLogin ? currentAccount() : QString());
        if (!isLogin && m_selection != nullptr) {
            // 注销/会话失效时清掉上一账号的乘客弹窗与选择状态，
            // 防止新账号回包按旧名单同名自动勾选。
            m_selection->clearForSessionChange();
        }
    });
    connect(m_session, &app::SessionFlow::statusMessage, this, [this](const QString &message) {
        statusBar()->showMessage(message);
    });
    connect(m_session, &app::SessionFlow::loginPageSetUpRequested,
            m_flowView, &app::FlowView::setUpLoginPage);
    connect(m_session, &app::SessionFlow::loginPageVisibilityRequested,
            m_flowView, &app::FlowView::showLoginPage);
    connect(m_session, &app::SessionFlow::confirmationRequested,
            m_flowView, &app::FlowView::showConfirmation);
    connect(m_statusPanel, &StatusBarPanel::loginRequested, m_session, &app::SessionFlow::showLogin);
    connect(m_statusPanel, &StatusBarPanel::logoutRequested, m_session, &app::SessionFlow::logout);

    // NotificationService 必须先于 createDockWidget() 构造——后者会
    // 把 m_notifications 传给 SettingDialog，再由它转给全部设置页。旧顺序里
    // 这里传的是 nullptr，微信"测试"按钮直接解引用导致崩溃，邮件测试与
    // wireServiceEvents() 也静默失败。依赖（executor/support/config/log）都是
    // 构造参数，此处已全部就绪。
    m_notifications = new app::NotificationService(
        m_executor, m_supportService, m_config, m_logBus, this);
    connect(m_supportService, &ISupportService::wxNotifyReplyReceived,
            m_notifications, &app::NotificationService::onWxNotifyReply, Qt::QueuedConnection);
    connect(m_supportService, &ISupportService::wxNotifyStatusReceived,
            m_notifications, &app::NotificationService::onWxNotifyStatus, Qt::QueuedConnection);
    connect(m_supportService, &ISupportService::webhookReplyReceived,
            m_notifications, &app::NotificationService::onWebhookReply, Qt::QueuedConnection);

    createDockWidget();
    createCentralWidget();
    // 几何初始化统一交给 restoreUiState——有已保存几何就恢复并钳制到
    // 屏幕内，没有才按 availableGeometry 计算安全尺寸并居中。这里不再无条件
    // resize(1200,800)，否则小屏（768p/150% 缩放）首帧必然出屏。
    restoreUiState();
    createUiComponent();
    // 顶栏渐变预设（Appearance/TopGradient）落到菜单栏与顶栏；none=保持各主题
    // 原有背景。旧版 light-gradient/dark-gradient 主题值在此迁移为粉蓝预设。
    const QString themeSetting = m_configService
                                     .value(app::theme::modeSettingKey(), QStringLiteral("light"))
                                     .value<QString>();
    const QString gradientSetting = m_configService
                                        .value(app::theme::topGradientSettingKey(), QStringLiteral("none"))
                                        .value<QString>();
    app::theme::applyHeaderGradient(menuBar(), m_topBar,
                                    app::theme::effectiveTopGradient(gradientSetting, themeSetting));

    m_music = new app::MusicController(m_config, this);
    // 按钮文案跟随真实播放状态，不再无条件显示“停止音乐”。
    playMusicPb->setText(m_music->isPlaying() ? tr("停止音乐") : tr("试听音乐"));
    connect(m_music, &app::MusicController::playingChanged, this, [this](bool playing) {
        playMusicPb->setText(playing ? tr("停止音乐") : tr("试听音乐"));
    });
    connect(m_music, &app::MusicController::playbackFailed, this, [this](const QString &reason) {
        showToast({reason, core::FeedbackSeverity::Error, false});
        statusBar()->showMessage(reason, 15000);
        if (m_logBus != nullptr) {
            m_logBus->post(reason, core::LogBus::LevelError);
        }
    });
    connect(playMusicPb, &QPushButton::clicked, m_music, &app::MusicController::toggle);

    // 抢票状态机与界面解耦：控制器只发信号，按钮文案/面板禁用/进度条都在这里接线。
    m_grab = new app::GrabController(m_executor, m_orderFlow, m_config,
                                     m_selection->selection(), m_logBus, this);
    m_grab->setShowPriceProvider([this]() { return m_showTicketPrice; });
    // 定时抢票优化按独立维护的首查 RTT 窗口计算提前量（按服务器维度，
    // 切 CDN 节点时清空）；不再读取时延折线图的时间段维度均值。
    m_grab->setAverageRttProvider([this]() -> int {
        return m_firstQueryRtt.averageMs();
    });
    // 抢票停止时统一走 QuerySessionController 的轮次失效（推进代次+cancel），
    // 与「停止查询」入口共用同一套协议，杜绝两个语义分叉的停止所有者。
    // 停止抢票（用户点停止、下单/候补成功、失败、会话失效等）只是把在途查询轮
    // 作废，查询本身没失败。传 false 让按钮回到"查询"，不要误落"重试"。
    m_grab->setRoundStopper([this]() { m_querySession.stopRound(false); });
    // 主行动按钮的三种文案与颜色：开始（主色）/ 抢票中（危险色）/ 等待起售（危险色，可取消）。
    const auto applyGrabButton = [this](bool pending) {
        const bool active = (m_grab != nullptr && m_grab->isActive());
        grabTicketPb->setText(pending ? tr("等待起售（可取消）")
                                     : (active ? tr("停止抢票") : tr("开始抢票")));
        const QString role = (pending || active)
            ? QString::fromLatin1(app::theme::names::kDangerButton)
            : QString::fromLatin1(app::theme::names::kPrimaryButton);
        app::theme::setStyleRole(grabTicketPb, role);
        if (m_compactGrabPb != nullptr) {
            m_compactGrabPb->setText(grabTicketPb->text());
            app::theme::setStyleRole(m_compactGrabPb, role);
        }
    };
    connect(grabTicketPb, &QPushButton::clicked, this, &MainWindow::toggleGrabWithValidation);
    connect(m_grab, &app::GrabController::confirmationRequested,
            m_flowView, &app::FlowView::showConfirmation);
    connect(m_selection->selection(), &SelectionModel::passengersChanged,
            this, [this]() { m_selection->clearFieldErrors(); invalidatePendingConfirmation(); });
    connect(m_selection->selection(), &SelectionModel::trainsChanged,
            this, [this]() { m_selection->clearFieldErrors(); invalidatePendingConfirmation(); });
    connect(m_selection->selection(), &SelectionModel::seatTypesChanged,
            this, [this]() { m_selection->clearFieldErrors(); invalidatePendingConfirmation(); });
    connect(m_grab, &app::GrabController::grabStateChanged, this, [this, applyGrabButton](bool active) {
        if (settingDialog != nullptr) {
            settingDialog->setGrabFixedTimeLocked(false, active);
        }
        applyGrabButton(false);
        m_query->setFlowBusy(active);
        if (!active) {
            // 抢票终止（手动停止/出票/失败/维护）时同步解除轮询态，
            // 否则主查询按钮停在“抢票轮询中”并永久禁用。这里显式双向收口，
            // 也覆盖 stopRound 先于 grabStateChanged(false) 发出、末轮查询仍在途的场景。
            m_query->setGrabPolling(false);
        } else {
            // 新一轮抢票清除上一轮的终态失败提示；手动停止不清，保留失败原因。
            m_flowFailure = false;
            hideInlineError();
        }
        m_grabPending = false;
        m_table->setFlowActive(active);
        refreshFlowState();
        m_statusPanel->setProgressVisible(active);
        if (m_grabBannerPresenter != nullptr) {
            if (active) {
                // 新一轮抢票：次数与计时从头开始，横幅持续可见。
                m_grabBannerPresenter->startRound();
                m_grabBannerPresenter->refresh();
            } else {
                m_grabBannerPresenter->stop();
            }
        }
        if (m_autoRefresh != nullptr) {
            m_autoRefresh->setBusyState(active, m_querySession.roundActive());
        }
        if (active) {
            m_selection->passengerDialog()->enterGrabTicketMode();
            m_selection->seatTypeDialog()->enterGrabTicketMode();
            m_selection->trainNoDialog()->enterGrabTicketMode();
            // 选座/选铺对话框纳入同一冻结协议。
            if (m_selection->seatDialog() != nullptr) {
                m_selection->seatDialog()->enterGrabTicketMode();
            }
        } else {
            m_selection->passengerDialog()->exitGrabTicketMode();
            m_selection->seatTypeDialog()->exitGrabTicketMode();
            m_selection->trainNoDialog()->exitGrabTicketMode();
            if (m_selection->seatDialog() != nullptr) {
                m_selection->seatDialog()->exitGrabTicketMode();
            }
        }
    });
    // 清除配置入口的可用性跟随抢票状态：抢票中 / 定时排队等待中禁用，并给出原因。
    auto refreshClearConfigAction = [this]() {
        if (m_clearConfigAction == nullptr) {
            return;
        }
        const bool busy = m_grab != nullptr && m_grab->isActive();
        m_clearConfigAction->setEnabled(!busy);
        const QString tip = busy
            ? tr("抢票进行中或定时抢票等待中，不能清除配置，请先停止抢票")
            : tr("清除所有已保存的配置并恢复默认值");
        m_clearConfigAction->setStatusTip(tip);
        m_clearConfigAction->setToolTip(tip);
    };
    connect(m_grab, &app::GrabController::grabStateChanged, this,
            [refreshClearConfigAction](bool) { refreshClearConfigAction(); });
    connect(m_grab, &app::GrabController::pendingStateChanged, this,
            [refreshClearConfigAction](bool) { refreshClearConfigAction(); });
    refreshClearConfigAction();
    connect(m_grab, &app::GrabController::pendingStateChanged, this,
            [this, applyGrabButton](bool pending) {
        if (settingDialog != nullptr) {
            settingDialog->setGrabFixedTimeLocked(pending, false);
        }
        applyGrabButton(pending);
        m_grabPending = pending;
        // 排队期间冻结查询条件与结果表，避免改条件清空已选车次后到点空转。
        m_query->setFlowBusy(pending);
        m_table->setFlowActive(pending);
        if (pending) {
            m_flowFailure = false;
            hideInlineError();
            if (m_grabBannerPresenter != nullptr) {
                m_grabBannerPresenter->beginPending();
                m_grabBannerPresenter->refresh();
            }
        } else {
            // 定时抢票取消（pending→false 但未进入抓票）后必须停掉 1Hz 横幅
            // 定时器并隐藏横幅，否则会一直空转；由 presenter 统一收口。
            if (m_grabBannerPresenter != nullptr) {
                m_grabBannerPresenter->endPending();
            }
        }
        refreshFlowState();
    });
    connect(m_grab, &app::GrabController::validationFailedMulti, this,
            [this](const QStringList &fields, const QString &message) {
        showToast({message, core::FeedbackSeverity::Error, false});
        // 一次性标红所有缺项，再展开清单并聚焦第一处。
        const bool hasListField = fields.contains(QLatin1String("passenger"))
                               || fields.contains(QLatin1String("train"))
                               || fields.contains(QLatin1String("seat"));
        if (hasListField) {
            if (!m_listUserVisible) {
                // 恢复用户偏好并把开关同步为勾选（若仍处窄窗，具体缺项弹窗仍由 focusField 展开）。
                m_listUserVisible = true;
                syncListPanelVisibility(false);
            }
            for (const QString &field : fields) {
                if (field == QLatin1String("passenger") || field == QLatin1String("train")
                    || field == QLatin1String("seat")) {
                    // focusField 会先清旧红标并聚焦弹出对应对话框；
                    // 之后再 markMissing 一次标红全部缺项（顺序不能反）。
                    m_selection->focusField(field);
                    break;
                }
            }
            m_selection->markMissing(fields);
        }
        if (fields.contains(QLatin1String("from"))) {
            m_query->showValidationError(message, nullptr);
            m_query->focusFromStation();
        } else if (fields.contains(QLatin1String("to"))) {
            m_query->showValidationError(message, nullptr);
        } else if (fields.contains(QLatin1String("time")) && settingDialog != nullptr) {
            settingDialog->showSettingsPage(QStringLiteral("grab"));
        }
    });
    connect(m_grab, &app::GrabController::queryDue, this, [this]() {
        // 标记来源为抢票轮询，被在途流程挡下时只写日志，不弹「手动刷新已跳过」。
        m_grabPollQuery = true;
        queryTicket();
        m_grabPollQuery = false;
    });
    connect(m_grab, &app::GrabController::preconnectTicketHostRequested, this, [this]() {
        if (m_queryService != nullptr) {
            // QNAM 不是线程安全的：预热命令与其它查询命令一样投递到网络线程。
            m_executor->post([query = m_queryService]() { query->preconnectTicketHost(); });
        }
    });
    connect(m_grab, &app::GrabController::preGrabLoginCheckRequested, this, [this]() {
        // 开抢前 2 分钟的预警探测：结果沿用 SessionFlow 的登录页/状态栏链路
        // （未登录或探测失败都会给出登录入口），不阻断到点进入抓票。
        // 登录命令同样必须投递到网络线程。
        if (m_loginService != nullptr) {
            m_executor->post([login = m_loginService]() { login->getLoginConf(); });
        }
    });
    connect(m_grab, &app::GrabController::beforeGrabEntered, this, [this]() {
        // 到点复用 start() 的完整校验，站名/乘车人/车次/席别任一缺失即取消排队并列出缺项。
        if (m_query != nullptr && !m_query->prepareQueryCondition()) {
            const QString reason = tr("排队到点后站名校验未通过，已取消本次抢票");
            showToast({reason, core::FeedbackSeverity::Error, false});
            m_grab->stopGrab();
            return;
        }
        QStringList missingFields;
        QString message;
        if (m_grab != nullptr && !m_grab->validateSelection(&missingFields, &message)) {
            showToast({tr("排队到点后%1，已取消本次抢票").arg(message),
                       core::FeedbackSeverity::Error, false});
            m_selection->markMissing(missingFields);
            m_grab->stopGrab();
        }
    });
    connect(m_grab, &app::GrabController::confirmationPendingNotice, this, [this]() {
        showToast({tr("抢票确认条尚待处理，请先完成或取消确认"),
                   core::FeedbackSeverity::Info, false});
    });
    connect(m_grab, &app::GrabController::maintenanceStopped, this,
            [this](const QString &reason) {
                showToast({reason, core::FeedbackSeverity::Info, false});
                statusBar()->showMessage(reason, 15000);
            });
    connect(m_grab, &app::GrabController::switchPriceDisplayRequested, this, [this]() {
        switchTicketShowType();
    });
    connect(m_grab, &app::GrabController::progressMaximumChanged, this,
            [this](int maximum) {
        if (m_grabBannerPresenter != nullptr) {
            m_grabBannerPresenter->noteInterval(maximum);
        }
        if (m_statusPanel != nullptr) {
            m_statusPanel->setProgressMaximum(maximum);
        }
    });
    connect(m_grab, &app::GrabController::progressResetRequested,
            m_statusPanel, &StatusBarPanel::resetProgress);
    connect(m_grab, &app::GrabController::progressStepRequested,
            m_statusPanel, &StatusBarPanel::advanceProgress);

    // 通知投递不挂在对话框上；AppController 把网络事实翻译成上述幂等动作。
    // m_notifications 已在 createDockWidget() 之前构造。
    m_appController = new app::AppController(
        m_loginService, m_queryService, m_passengerService, m_orderFlow, m_supportService,
        m_grab, m_music, m_notifications, m_config, m_executor, this);
    // 终态失败是持久事实（toast 4 秒后消失就没了），落点固定为
    // toast 即时提示 + 日志留痕 + 结果区常驻失败横幅（原因/查看日志/重新登录）
    // + 状态面板“抢票失败”。手动停止即清态，但终态失败标记要跨 grabStateChanged(false)
    // 存活，直到新一轮抢票/查询或用户主动关闭横幅才清除。
    // AppController 只翻译事实，具体展示在这里完成，避免它反向依赖 MainWindow。
    connect(m_appController, &app::AppController::flowFailed, this,
            [this](const core::FeedbackMessage &feedback) {
                showToast(feedback);
                statusBar()->showMessage(feedback.text, 15000);
                m_logBus->post(feedback.text, feedback.severity == core::FeedbackSeverity::Error
                                                  ? core::LogBus::LevelError : core::LogBus::LevelInfo);
                if (feedback.severity == core::FeedbackSeverity::Error) {
                    if (feedback.nonBlocking) {
                        // 混合模式候补本轮跳过但抓票仍在继续，不置终态失败红条。
                        const QString hint = tr("候补本轮已跳过：%1（继续抢票中）").arg(feedback.text);
                        statusBar()->showMessage(hint, 15000);
                        return;
                    }
                    m_lastFailureCategory = feedback.category;
                    showInlineError(tr("抢票失败"), feedback.text, true);
                    // 按失败类别决定常驻横幅动作，不再一律「重新登录/重试」。
                    if (feedback.category == core::FailureCategory::SessionExpired) {
                        m_inlinePromptView->configureRetry(tr("重新登录"), true);
                    } else if (feedback.category == core::FailureCategory::Transient) {
                        m_inlinePromptView->configureRetry(tr("重试"), true);
                    } else {
                        m_inlinePromptView->configureRetry(QString(), false);
                    }
                    m_flowFailure = true;
                    refreshFlowState();
                }
            });
    // 出票/候补成功：常驻横幅 + 状态栏同步“出票成功”。
    connect(m_appController, &app::AppController::ticketedReady,
            this, &MainWindow::showTicketedBanner);
    // 只候补模式已有待支付候补单，展示中性常驻横幅与「去支付」。
    connect(m_appController, &app::AppController::pendingCandidateOrderExists,
            this, [this]() {
                showPendingOrderBanner(tr("您已有待支付候补订单，请在 20 分钟内完成支付"), true);
            });
    // 自动冻结车次的可见提示与解冻入口。
    connect(m_appController, &app::AppController::frozenTrainNotice,
            this, &MainWindow::showFrozenTrainNotice);
    connect(m_appController, &app::AppController::userNotice, this,
            [this](const core::FeedbackMessage &feedback) {
                showToast(feedback);
                statusBar()->showMessage(feedback.text, 8000);
            });
    // 出票通知投递失败不静默淹没在日志里，追加到成功横幅并给设置入口。
    connect(m_notifications, &app::NotificationService::deliveryResult, this,
            &MainWindow::handleDeliveryResult, Qt::QueuedConnection);
    connect(m_notifications, &app::NotificationService::deliveryChannelDisabled, this,
            [this](const QString &channel, const QString &message, bool ticketed) {
                if (!ticketed) {
                    return;
                }
                const QString item = tr("%1：%2").arg(channel, message);
                if (!m_disabledChannelTexts.contains(item)) {
                    m_disabledChannelTexts.append(item);
                }
                const QString joined = m_disabledChannelTexts.join(tr("；"));
                const QString hint = tr("%1（<a href=\"notify\">开启出票通知</a>）")
                                         .arg(joined);
                if (m_notificationHintLabel != nullptr) {
                    m_notificationHintLabel->setText(hint);
                    m_notificationHintLabel->setAccessibleName(joined);
                    m_notificationHintLabel->show();
                }
                // 横幅已收起时不能静默丢弃：走 toast + 状态栏。
                if (m_successBanner == nullptr || m_successBanner->isHidden()) {
                    showToast({joined, core::FeedbackSeverity::Info, false});
                    statusBar()->showMessage(joined, 8000);
                }
            }, Qt::QueuedConnection);

    restoreQueryConditionUi();

    statusBar()->showMessage(QStringLiteral("准备就绪"));
    connectServiceEvents();
    connectDialogSignals();
}

void MainWindow::connectDialogSignals()
{
    // 选择区内部的互相联动（tips 标签、座位人数、推乘客名单）已移进 SelectionPanel。

    // 对时是应用级动作：设置页只发信号，由主窗口执行。
    connect(settingDialog, &SettingDialog::timeSyncRequested, this, &MainWindow::syncTime);
    // 主题切换即时生效（QSS 变体 + 调色板整体重刷，图表/日志经 Notifier 同步）；
    // 主题换了要按当前渐变预设重落 headerGradient（浅/暗色渐变色值不同）。
    connect(settingDialog, &SettingDialog::appearanceThemeChanged, this,
            [this](const QString &mode) {
                app::theme::applyTheme(*qApp, app::theme::modeFromSetting(mode), m_logBus);
                app::theme::applyHeaderGradient(
                    menuBar(), m_topBar,
                    app::theme::effectiveTopGradient(
                        m_configService.value(app::theme::topGradientSettingKey(),
                                              QStringLiteral("none"))
                            .value<QString>(),
                        mode));
            });
    // 渐变预设切换只重落属性，调色板与 QSS 变体不动。
    connect(settingDialog, &SettingDialog::appearanceTopGradientChanged, this,
            [this](const QString &presetId) {
                app::theme::applyHeaderGradient(menuBar(), m_topBar, presetId);
            });
    // 筛选对话框改条件后即时重过滤，不再让用户手动再点一次查询。
    // 筛选条件变更 150ms 防抖：用可重启的成员定时器合并连续变更，
    // 失效场景：每次变更都 singleShot 一个新定时器，拖动筛选会各渲染一遍。
    if (m_filterDebounceTimer == nullptr) {
        m_filterDebounceTimer = new QTimer(this);
        m_filterDebounceTimer->setSingleShot(true);
        m_filterDebounceTimer->setInterval(150);
        connect(m_filterDebounceTimer, &QTimer::timeout, this, [this]() {
            if (m_hasLastQueryResult && !m_querySession.roundActive() && !isTicketFlowBusy()) {
                renderQueryResult(m_lastQueryResult);
            }
        });
    }
    connect(filterDialog, &FilterDialog::filterChanged, this, [this]() {
        if (!m_hasLastQueryResult || m_querySession.roundActive() || isTicketFlowBusy()) {
            return;
        }
        if (m_filterDebounceTimer != nullptr) {
            m_filterDebounceTimer->start();
        }
    });
}

void MainWindow::showFilterDialog()
{
    if (filterDialog == nullptr) {
        return;
    }
    filterDialog->show();
    filterDialog->raise();
    filterDialog->activateWindow();
}

void MainWindow::setUp()
{
    m_selection->setUp();
    m_session->setUp();
    selltimeDialog->setup();
    selltimeDialog->setQueryText((*m_config).userConfig.staFromName);
}

void MainWindow::connectServiceEvents()
{
    // 各组件自己的网络信号各自接线，主窗口只保留跨组件编排所需的连接。
    m_logDock->wireLogBus(m_logBus);
    selltimeDialog->wireServiceEvents();
    settingDialog->wireServiceEvents();
    connect(m_metrics, &NetMetrics::statisticsUpdated, this, [this](const QVector<int> &values) {
        statChart->update(values);
    }, Qt::QueuedConnection);
    connect(m_metrics, &NetMetrics::delayUpdated,
            delayChart, &LineChartView::update, Qt::QueuedConnection);
    connect(m_metrics, &NetMetrics::networkQualityUpdated,
            this, &MainWindow::updateNetQualityStatus, Qt::QueuedConnection);
    // 首查 RTT 独立样本窗口：只收成功请求 RTT（<=0 的失败样本由窗口丢弃）。
    connect(m_metrics, &NetMetrics::networkQualityUpdated, this, [this](int milliseconds) {
        m_firstQueryRtt.addSample(milliseconds);
    }, Qt::QueuedConnection);
    connect(m_queryService, &IQueryService::queryFailed, this,
            [this](quint64 generation, const core::FeedbackMessage &feedback) {
                // 只有当前活跃轮的失败事实才能结算；旧轮迟到失败不得停掉
                // 新轮看门狗、清掉新轮忙态或弹出属于上一轮的提示。
                if (!m_querySession.settle(generation)) {
                    return;
                }
                noteGrabRoundFinished();
                // 严重程度由发送方给出，不再靠中文关键字猜测。
                const bool isError = feedback.severity == core::FeedbackSeverity::Error;
                // 收到本轮网络侧事实即停看门狗；代次不变（结果去向由 presenter 决定）。
                if (m_query != nullptr) {
                    m_query->setQueryRetry(isError || feedback.retryable);
                    m_query->setQueryBusy(false);
                }
                if (isError) {
                    // 空表时把“正在查询…”占位切成错误态；非空表保留上一轮结果。
                    if (m_table != nullptr) {
                        m_table->settleResultTableOnFailure(feedback.text);
                    }
                    if (m_resultSummary != nullptr) {
                        m_resultSummary->setText(
                            tr("更新失败 %1")
                                .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss"))));
                    }
                    if (m_filterAppliedLabel != nullptr) {
                        m_filterAppliedLabel->hide();
                    }
                    refreshFlowState();
                    showInlineError(tr("查询失败"), feedback.text);
                }
                showToast(feedback);
                m_logBus->post(feedback.text, feedback.severity == core::FeedbackSeverity::Error
                                                  ? core::LogBus::LevelError : core::LogBus::LevelInfo);
            },
            Qt::QueuedConnection);
    // 乘车人提示与查询轮无关，只展示，绝不能 settle() 或清忙态——
    // 否则查询在途时一条无关提示会停掉看门狗，回包丢失后抢票轮次静默卡死。
    if (m_passengerService != nullptr) {
    connect(m_passengerService, &IPassengerService::passengerRefreshFinished, this,
            [this](bool) {
                if (m_selection != nullptr) {
                    m_selection->passengerDialog()->setRefreshBusy(false);
                }
            }, Qt::QueuedConnection);
    connect(m_passengerService, &IPassengerService::passengerNotice, this,
            [this](const core::FeedbackMessage &feedback) {
                showToast(feedback);
                statusBar()->showMessage(feedback.text, 8000);
                m_logBus->post(feedback.text, feedback.severity == core::FeedbackSeverity::Error
                                                  ? core::LogBus::LevelError : core::LogBus::LevelInfo);
                // 乘车人刷新失败也要在弹窗内可见，不只靠底部短暂 Toast。
                if (m_selection != nullptr && feedback.severity == core::FeedbackSeverity::Error) {
                    m_selection->passengerDialog()->showRefreshError(feedback.text);
                }
            },
            Qt::QueuedConnection);
    }
    connect(m_supportService, &ISupportService::stationNamesReceived, this,
            [this](const StationDirectory &directory) {
                if (!hasStationNameCompleter()) {
                    setStationNameCompleter(directory);
                } else {
                    // 目录就绪后重解析三字码并清除旧的"目录尚未加载"错误，不让提示卡死。
                    m_query->refreshStationCodesFromDirectory();
                    if (m_stationDir.isEmpty()) {
                        m_stationDir = directory;
                    }
                }
            },
            Qt::QueuedConnection);
    // 目录拉取失败必须可见，不能只留「请稍候重试」无出口。
    connect(m_supportService, &ISupportService::stationNamesFetchFailed, this,
            [this](const QString &reason) {
                showToast({reason, core::FeedbackSeverity::Error, false});
                statusBar()->showMessage(reason, 10000);
                if (m_query != nullptr) {
                    m_query->setRefreshHint(tr("车站目录下载失败"));
                }
            }, Qt::QueuedConnection);
    // 分析已在回包线程完成；界面拿到的就是完整结果，不再为拿分析另发通知。
    connect(m_queryService, &IQueryService::ticketAnalysisReady, m_presenter,
            &app::QueryPresenter::onTicketAnalysisReady, Qt::QueuedConnection);
    connect(m_queryService, &IQueryService::stopStationResultReceived,
            m_stopStations, &app::StopStationFlow::show, Qt::QueuedConnection);
    // 乘车人完整资料不再在界面镜像：由 QueryTicket 在分析前从网络侧 sessionData
    // 按值填入 SelectionContext。界面只经 passengerListsUpdated 展示"选了谁"。
    // 载荷是结构化 Passenger，界面按身份值搬移，不再按展示串猜人。
    if (m_passengerService != nullptr) {
        connect(m_passengerService, &IPassengerService::passengerListsUpdated, this,
                [this](const QList<core::Passenger> &selected, const QList<core::Passenger> &unselected) {
                    // 刷新后保留用户在弹窗里手动排好的选中顺序，并用名单结果解除忙碌态。
                    m_selection->passengerDialog()->applyPassengerLists(selected, unselected);
                }, Qt::QueuedConnection);
    }
    connect(m_payService, &IPayService::paymentPageReady, this, [this](const QUrl &url) {
        // 这里不能拿 m_payQueryRound == 0 拦截：自动唤起路径（出票成功后主动
        // 唤起支付）不经 launchPayQuery，轮号恒为 0，按 0 拦截会把自动支付页
        // 静默吞掉，用户只看到"正在主动唤起支付"却永远等不到浏览器。
        // 超时作废已由网络层兜底：12s 超时触发 cancelManualPayQuery，作废轮次
        // 的回包在 sendPayRequest 处丢弃，能到达本槽的 pageReady 必然来自
        // 活动轮次。这里只负责收口手动轮次的忙态并打开浏览器。
        m_payQueryRound = 0;
        m_payQueryBusy = false;
        if (m_payPageTimer != nullptr) {
            m_payPageTimer->stop();
        }
        if (m_successBannerPayPb != nullptr) {
            m_successBannerPayPb->setEnabled(true);
            m_successBannerPayPb->setText(tr("去支付"));
        }
        const bool opened = QDesktopServices::openUrl(url);
        const QString message = opened
            ? _("已在浏览器中打开支付页面，请在浏览器中完成支付")
            : _("打开支付页面失败，请前往12306网站或12306手机APP完成支付");
        formatOutput(message);
        // 支付页打开失败的重试必须重新请求/打开支付页，不能回落成查余票。
        // 运行日志不再自动展开：用户隐藏日志的偏好必须保持，失败提示由 Toast 承担。
        showToast({message, opened ? core::FeedbackSeverity::Info : core::FeedbackSeverity::Error,
                   !opened, core::ToastAction::RetryPaymentPage});
    }, Qt::QueuedConnection);
    // 支付结局必须用户可见。失效场景：支付失败只写 LogDock（默认
    // 隐藏），用户点"支付未支付订单"后界面毫无反应。这里把结局送到状态栏并
    // 通过 Toast 提示，category 非空（失败）时额外提示；不再自动展开日志栏。
    connect(m_payService, &IPayService::paymentFinished, this,
            [this](core::payflow::PayFlowState, const QString &category, const QString &detail) {
                // 状态栏/Toast 只展示中文映射文案；原始枚举 token（如 session-expired）只写日志。
                const bool failed = !category.isEmpty();
                const QString mapped = failed ? app::paymentFailureUserText(category) : QString();
                const bool detailIsToken = !detail.isEmpty() && detail == category;
                const QString text = failed
                    ? (detail.isEmpty() || detailIsToken ? mapped
                                                       : QStringLiteral("%1：%2").arg(mapped, detail))
                    : detail;
                if (!text.isEmpty()) {
                    if (m_logBus != nullptr) {
                        const QString logLine = failed
                            ? QStringLiteral("[%1] %2").arg(category, detail.isEmpty() ? mapped : detail)
                            : detail;
                        m_logBus->post(logLine, failed ? core::LogBus::LevelError
                                                       : core::LogBus::LevelInfo);
                    }
                    statusBar()->showMessage(text, 15000);
                    m_payQueryRound = 0;
                    m_payQueryBusy = false;
                    if (m_payPageTimer != nullptr) {
                        m_payPageTimer->stop();
                    }
                    if (m_successBannerPayPb != nullptr) {
                        m_successBannerPayPb->setEnabled(true);
                        m_successBannerPayPb->setText(tr("去支付"));
                    }
                    showToast({text, category.isEmpty() ? core::FeedbackSeverity::Info
                                                       : core::FeedbackSeverity::Error, false});
                    // 服务端确认没有待支付订单时，把横幅改为中性文案
                    // （兼顾用户已在浏览器付完款与 20 分钟超时取消），并提供「我已完成支付」。
                    if (category.isEmpty() && m_pendingOrder && text.contains(tr("当前没有待支付的订单"))) {
                        const QString neutral = tr("未查询到待支付订单（可能已完成支付或超时取消）");
                        if (m_successBannerLabel != nullptr) {
                            m_successBannerLabel->setText(neutral);
                            m_successBannerLabel->setAccessibleName(neutral);
                        }
                        if (m_successBanner != nullptr) {
                            m_successBanner->show();
                        }
                        if (m_pendingOrderBar != nullptr) {
                            m_pendingOrderBar->hide();
                        }
                        // 服务端确认无待支付单后清掉内存待支付态，横幅转中性文案。
                        m_pendingOrder = false;
                        m_pendingOrderCandidate = false;
                        refreshFlowState();
                    }
                }
            }, Qt::QueuedConnection);
    // net 只给事实值与原始链接；标题、正文（含 HTML）、图标都在这里决定。
    connect(m_supportService, &ISupportService::midStationNotificationReady,
            this, [this](const net::MidStationNotice &notice, const QUrl &url) {
        if (!notifyMng) {
            return;
        }
        notifyMng->notify(QTime::currentTime().toString(QStringLiteral("hh:mm:ss")),
                          app::midStationMessage(notice),
                          QStringLiteral("://img/train_icon.png"),
                          url.toString());
    }, Qt::QueuedConnection);
    connect(m_supportService, &ISupportService::updateInfoReceived,
            m_update, &app::UpdateFlow::showUpdateInfo, Qt::QueuedConnection);
    // 清单里的「编辑」只提意图：由主窗口把设置对话框带到对应页签。
    connect(m_selection, &SelectionPanel::settingsPageRequested,
            settingDialog, &SettingDialog::showSettingsPage);

    // 开关仍在设置页；它变了就刷新清单里的只读状态。
    connect(settingDialog, &SettingDialog::optionalSettingChanged, this, [this]() {
        m_selection->refreshOptionalState();
    });

    // 匿名查询从关切到开：只转发意图，真正的引导由组合根投递到网络线程。
    connect(settingDialog, &SettingDialog::anonymousQueryEnabled, this, [this]() {
        if (m_anonymousQueryBootstrapApplier) {
            m_anonymousQueryBootstrapApplier();
        }
    });

    // CDN 编排整体交给 CdnSettingsController：窗口只把设置页的两个意图接上去。
    // 读配置、跨线程 QPointer 判活与排队、探测取消都在控制器内；testFinished
    // 已在构造函数里接到设置页，Qt 连接会在对话框析构时自动断开。
    connect(settingDialog, &SettingDialog::cdnConfigChanged,
            m_cdnController, &app::CdnSettingsController::applyConfig);
    connect(settingDialog, &SettingDialog::cdnConfigChanged,
            this, &MainWindow::refreshCdnStatus);
    // 首查 RTT 按服务器维度维护：节点/开关/端口变更后旧服务器的样本必须清空；
    // 时延折线图按时间段维度展示，不随 CDN 切换清空。
    connect(settingDialog, &SettingDialog::cdnConfigChanged, this, [this]() {
        m_firstQueryRtt.clear();
    });
    connect(settingDialog, &SettingDialog::cdnEnabledFromOff,
            m_cdnController, &app::CdnSettingsController::requestDnsAddresses);
    connect(settingDialog, &SettingDialog::cdnTestRequested,
            m_cdnController, &app::CdnSettingsController::testNodes);
    connect(settingDialog, &SettingDialog::cdnLocationRequested,
            m_cdnController, &app::CdnSettingsController::requestIpLocations);
    // 用户选定地域：按该地域 DNS 解析节点，结果仍走 dnsAddressesReady → 下拉框。
    connect(settingDialog, &SettingDialog::cdnRegionDnsRequested,
            this, [this](const QString &regionKey) {
                Q_UNUSED(regionKey)
                // 地域 key 已由设置页写入 kCdnDnsRegion 配置，controller 从配置读取。
                m_cdnController->requestDnsAddresses();
            });
    // 关闭 CDN 时取消在途 DNS 解析（迟到回包不得再改界面/已应用节点）。
    connect(settingDialog, &SettingDialog::cdnDnsCancelRequested, this, [this]() {
        if (m_cdnController != nullptr) {
            m_cdnController->cancelDns();
        }
    });
    // 取消在途 DNS 时给设置页一个终态，避免「正在获取…」残留。
    connect(m_cdnController, &app::CdnSettingsController::dnsCancelled,
            settingDialog, [this]() {
                settingDialog->showRegionDnsResult(
                    settingDialog->tr("DNS 解析已取消，可重新选择地域或解析方式重试。"));
            });
}

void MainWindow::updateLatencyChart(int d)
{
    m_logDock->updateLatency(d);
}

void MainWindow::createDockWidget()
{
    m_logDockWidget = new QDockWidget(tr("运行日志"), this);
    m_logDockWidget->setObjectName(QStringLiteral("logDock"));
    // 只设一次：Movable | Closable。失效场景：连调两次 setFeatures，
    // 第二次把 Movable 覆盖掉了，这里一并修掉。
    m_logDockWidget->setFeatures(QDockWidget::DockWidgetMovable
                                 | QDockWidget::DockWidgetClosable);
    m_logDockWidget->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);

    m_logDock = new LogDock(m_logDockWidget);
    m_logDock->setFlowBusyChecker([this]() { return isTicketFlowBusy(); });

    // LogDock 自带过滤、搜索、清空与历史提交工具条；QDockWidget 直接持有它，
    // 不再外包 logContainer，widget() 返回的就是 LogDock 本身。
    m_logDockWidget->setWidget(m_logDock);
    addDockWidget(Qt::BottomDockWidgetArea, m_logDockWidget);
    // 标题栏 X / 浮动窗关闭会发 QEvent::Close，用它识别显式用户关闭；
    // 最小化主窗口或拖动 dock 只发 Hide/visibilityChanged，不是用户偏好变更。
    m_logDockWidget->installEventFilter(this);
    // 可见性统一交给 restoreUiState() 按配置决定：默认显示运行日志，
    // 用户上次主动折叠过的偏好由 kMainWindowLogVisible 记住并恢复。

    settingDialog = new SettingDialog(m_notifications, m_config, m_configService, this);
    settingDialog->setUp();
}

void MainWindow::createCentralWidget()
{
    QWidget *central = new QWidget(this);

    // 顶栏：品牌、账号、设置、更多。网络与对时状态只留在状态栏，避免两处真相。
    QWidget *topBar = new QWidget;
    topBar->setObjectName(QStringLiteral("topBar"));
    m_topBar = topBar;
    QHBoxLayout *topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(12, 8, 12, 8);
    topLayout->setSpacing(8);

    QLabel *brand = new QLabel(tr("云映 12306"));
    brand->setObjectName(QStringLiteral("appTitle"));
    topLayout->addWidget(brand);
    topLayout->addStretch();

    // 窄窗折叠清单时顶栏保留主行动按钮，文案与右侧主按钮同步。
    m_compactGrabPb = new QPushButton(tr("开始抢票"));
    m_compactGrabPb->setObjectName(QStringLiteral("primaryButton"));
    m_compactGrabPb->setFixedHeight(app::ui::kCompactButtonHeight);
    m_compactGrabPb->setAccessibleName(tr("开始或停止抢票"));
    m_compactGrabPb->hide();
    connect(m_compactGrabPb, &QPushButton::clicked, this, &MainWindow::toggleGrabWithValidation);
    topLayout->addWidget(m_compactGrabPb);

    // 开关以“抢票清单”命名，勾选态表达用户偏好，窄窗折叠不改勾选。
    m_listToggle = new QToolButton;
    m_listToggle->setObjectName(QStringLiteral("listToggle"));
    m_listToggle->setText(tr("抢票清单"));
    m_listToggle->setCheckable(true);
    m_listToggle->setChecked(true);
    m_listToggle->setToolTip(tr("显示/隐藏右侧抢票清单（窄窗口下自动临时折叠）"));
    m_listToggle->setAccessibleName(tr("抢票清单显示开关"));
    connect(m_listToggle, &QToolButton::toggled, this, [this](bool visible) {
        // 用户主动切换只改偏好；窄窗下显式勾选可临时展开清单。
        m_listUserVisible = visible;
        if (!visible) {
            m_listForceExpanded = false;
        } else if (m_listPanel != nullptr && !m_listPanel->isVisible()) {
            m_listForceExpanded = true;
        }
        syncListPanelVisibility(false);
    });
    topLayout->addWidget(m_listToggle);

    m_statusPanel->loginButton()->setToolTip(tr("登录/注销 12306 账号"));
    topLayout->addWidget(m_statusPanel->loginButton());

    QPushButton *settingsPb = new QPushButton(tr("设置"));
    settingsPb->setToolTip(tr("打开设置"));
    connect(settingsPb, &QPushButton::clicked, settingDialog, &SettingDialog::show);
    topLayout->addWidget(settingsPb);

    // 移除顶栏重复的「工具」菜单；完整功能目录统一由原生菜单栏承担。

    // 查询条：出发站 ⇄ 到达站 · 日期 · 查询 · 显示票价（低频工具已归入菜单栏）。
    QWidget *queryBar = new QWidget;
    queryBar->setObjectName(QStringLiteral("queryBar"));
    QHBoxLayout *queryLayout = new QHBoxLayout(queryBar);
    queryLayout->setContentsMargins(12, 6, 12, 6);
    queryLayout->setSpacing(0);
    queryLayout->addWidget(m_query->widget());

    // 主体：左侧结果表格，右侧“抢票清单”。主行动紧挨前置条件。
    m_splitter = new QSplitter(Qt::Horizontal);
    m_splitter->setObjectName(QStringLiteral("mainSplitter"));
    m_splitter->setChildrenCollapsible(false);

    // QSS 用 "QWidget#resultPanel QPushButton#linkButton" 收紧标题行里的链接按钮热区，改名需同步。
    QWidget *resultPanel = new QWidget;
    resultPanel->setObjectName(QStringLiteral("resultPanel"));
    QVBoxLayout *resultLayout = new QVBoxLayout(resultPanel);
    resultLayout->setContentsMargins(8, 8, 4, 0);
    resultLayout->setSpacing(6);
    QHBoxLayout *resultHeader = new QHBoxLayout;
    resultHeader->setSpacing(8);
    QLabel *resultTitle = new QLabel(tr("余票结果"));
    // 余票结果是表格上方的说明性标题，不是面板主标题：套 #panelTitle 的 14px 粗体加
    // 2/4px 上下 padding 会让这一行比 30px 的车次行还高。独立 objectName 后在 QSS 里
    // 收成常规字重、无 padding，垂直预算还给车次列表。
    resultTitle->setObjectName(QStringLiteral("resultPanelTitle"));
    m_resultSummary = new QLabel(tr("尚未查询"));
    m_resultSummary->setObjectName(QStringLiteral("resultSummary"));
    QPushButton *filterPb = new QPushButton(tr("查看 · 修改筛选"));
    filterPb->setObjectName(QStringLiteral("linkButton"));
    // 与刷新按钮同款链接按钮热区与键盘可聚焦轮廓。
    filterPb->setMinimumSize(app::ui::kLinkButtonMinWidth, app::ui::kLinkButtonMinHeight);
    filterPb->setCursor(Qt::PointingHandCursor);
    filterPb->setToolTip(tr("查看或修改车型、同城站与出发时间筛选条件"));
    filterPb->setAccessibleName(tr("查看 · 修改筛选"));
    connect(filterPb, &QPushButton::clicked, this, &MainWindow::showFilterDialog);
    QPushButton *refreshPb = new QPushButton(tr("刷新"));
    refreshPb->setObjectName(QStringLiteral("linkButton"));
    // 链接样式按钮也保证足够的点击热区与键盘可聚焦轮廓。
    refreshPb->setMinimumSize(app::ui::kLinkButtonMinWidth, app::ui::kLinkButtonMinHeight);
    refreshPb->setCursor(Qt::PointingHandCursor);
    refreshPb->setToolTip(tr("立即刷新余票（F5）；查询或抢票进行中会提示"));
    refreshPb->setAccessibleName(tr("刷新余票"));
    connect(refreshPb, &QPushButton::clicked, this, &MainWindow::queryTicket);
    resultHeader->addWidget(resultTitle);
    resultHeader->addWidget(m_resultSummary);
    resultHeader->addStretch();
    resultHeader->addWidget(filterPb);
    resultHeader->addWidget(refreshPb);
    resultLayout->addLayout(resultHeader);

    // 非模态确认/错误条：抢票确认默认焦点在"取消"，运行期错误可关闭并跳日志。
    // 与 toast 不同，它常驻结果区直到用户处理，不依赖 4 秒计时。
    QFrame *inlinePrompt = new QFrame;
    inlinePrompt->setObjectName(QStringLiteral("inlinePrompt"));
    inlinePrompt->setAttribute(Qt::WA_StyledBackground, true);
    QHBoxLayout *inlineLayout = new QHBoxLayout(inlinePrompt);
    inlineLayout->setContentsMargins(10, 6, 10, 6);
    inlineLayout->setSpacing(8);
    QScrollArea *inlinePromptScroll = new QScrollArea;
    inlinePromptScroll->setObjectName(QStringLiteral("inlinePromptScroll"));
    inlinePromptScroll->setFrameShape(QFrame::NoFrame);
    inlinePromptScroll->setWidgetResizable(true);
    inlinePromptScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inlinePromptScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    inlinePromptScroll->setFocusPolicy(Qt::NoFocus);
    inlinePromptScroll->viewport()->setAutoFillBackground(false);
    QWidget *inlineScrollContent = new QWidget;
    inlineScrollContent->setObjectName(QStringLiteral("inlinePromptScrollContent"));
    inlineScrollContent->setAutoFillBackground(false);
    QVBoxLayout *inlineScrollLayout = new QVBoxLayout(inlineScrollContent);
    inlineScrollLayout->setContentsMargins(0, 0, 0, 0);
    inlineScrollLayout->setSpacing(0);
    QLabel *inlinePromptLabel = new QLabel;
    inlinePromptLabel->setObjectName(QStringLiteral("inlinePromptLabel"));
    inlinePromptLabel->setWordWrap(true);
    inlinePromptLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    inlineScrollLayout->addWidget(inlinePromptLabel);
    inlinePromptScroll->setWidget(inlineScrollContent);
    inlineLayout->addWidget(inlinePromptScroll, 1);
    QPushButton *inlineCancelPb = new QPushButton(tr("取消"));
    QPushButton *inlineAcceptPb = new QPushButton(tr("开始抢票"));
    inlineAcceptPb->setObjectName(QStringLiteral("primaryButton"));
    // 终态失败横幅的“重新登录/重试”动作，仅失败态可见。
    QPushButton *inlineRetryPb = new QPushButton(tr("重新登录/重试"));
    inlineRetryPb->setObjectName(QStringLiteral("secondaryButton"));
    inlineRetryPb->hide();
    // 动作按钮纵向排列在右侧，给正文留出更多横向空间。
    QVBoxLayout *inlineActions = new QVBoxLayout;
    inlineActions->setContentsMargins(0, 0, 0, 0);
    inlineActions->setSpacing(6);
    inlineActions->addWidget(inlineRetryPb);
    inlineActions->addWidget(inlineCancelPb);
    inlineActions->addWidget(inlineAcceptPb);
    inlineActions->addStretch(1);
    inlineLayout->addLayout(inlineActions);
    inlinePrompt->hide();
    resultLayout->addWidget(inlinePrompt);

    // 出票/候补成功常驻横幅：4 秒 toast 不足以承载支付引导，这里保留到手动关闭。
    m_successBanner = new QFrame;
    m_successBanner->setObjectName(QStringLiteral("successBanner"));
    m_successBanner->setAttribute(Qt::WA_StyledBackground, true);
    QVBoxLayout *successLayout = new QVBoxLayout(m_successBanner);
    successLayout->setContentsMargins(10, 6, 10, 6);
    successLayout->setSpacing(4);
    QHBoxLayout *successRow = new QHBoxLayout;
    successRow->setSpacing(8);
    m_successBannerLabel = new QLabel;
    m_successBannerLabel->setObjectName(QStringLiteral("successBannerLabel"));
    m_successBannerLabel->setWordWrap(true);
    successRow->addWidget(m_successBannerLabel, 1);
    QPushButton *payPb = new QPushButton(tr("去支付"));
    m_successBannerPayPb = payPb;
    payPb->setObjectName(QStringLiteral("primaryButton"));
    payPb->setToolTip(tr("复用 12306 支付链路打开待支付订单页"));
    m_payPageTimer = new QTimer(this);
    m_payPageTimer->setSingleShot(true);
    m_payPageTimer->setInterval(12 * 1000);
    connect(m_payPageTimer, &QTimer::timeout, this, [this]() {
        m_payQueryBusy = false;
        // 超时即作废本轮并通知网络线程中止在途支付查询；旧轮迟到回包
        // 不再打开浏览器，重试能重新进入支付状态机。
        m_payQueryRound = 0;
        if (m_executor != nullptr && m_payService != nullptr) {
            m_executor->post([pay = m_payService]() { pay->cancelManualPayQuery(); });
        }
        if (m_successBannerPayPb != nullptr) {
            m_successBannerPayPb->setEnabled(true);
            m_successBannerPayPb->setText(tr("去支付"));
        }
        showToast({tr("获取支付页面超时，请重试或前往 12306 官网订单页"),
                   core::FeedbackSeverity::Error, true, core::ToastAction::RetryPaymentPage});
    });
    connect(payPb, &QPushButton::clicked, this, &MainWindow::requestPaymentPage);
    // 支付完成后用户可主动确认「我已完成支付」，清掉待支付事实，
    // 不再让横幅一直停留在「待支付」且无收口入口。
    m_successBannerPaidPb = new QPushButton(tr("我已完成支付"));
    connect(m_successBannerPaidPb, &QPushButton::clicked, this, &MainWindow::clearPendingOrder);
    QPushButton *dismissPb = new QPushButton(tr("收起提醒"));
    connect(dismissPb, &QPushButton::clicked, this, &MainWindow::hideTicketedBanner);
    successRow->addWidget(dismissPb);
    successRow->addWidget(m_successBannerPaidPb);
    successRow->addWidget(payPb);
    successLayout->addLayout(successRow);

    // 出票通知投递失败常驻提示（带直达设置页的链接），默认隐藏。
    m_notificationHintLabel = new QLabel;
    m_notificationHintLabel->setObjectName(QStringLiteral("notificationDeliveryHint"));
    m_notificationHintLabel->setTextFormat(Qt::RichText);
    m_notificationHintLabel->setOpenExternalLinks(false);
    m_notificationHintLabel->setTextInteractionFlags(Qt::LinksAccessibleByKeyboard
                                                     | Qt::TextBrowserInteraction);
    m_notificationHintLabel->setFocusPolicy(Qt::TabFocus);
    m_notificationHintLabel->setWordWrap(true);
    connect(m_notificationHintLabel, &QLabel::linkActivated, this,
            [this](const QString &link) {
                if (settingDialog != nullptr) {
                    settingDialog->showSettingsPage(link);
                }
            });
    m_notificationHintLabel->hide();
    successLayout->addWidget(m_notificationHintLabel);
    m_successBanner->hide();
    resultLayout->addWidget(m_successBanner);

    // 收起提醒后仍保留一行紧凑待支付入口，待支付事实只在本次会话内存中保留。
    m_pendingOrderBar = new QFrame;
    m_pendingOrderBar->setObjectName(QStringLiteral("pendingOrderBar"));
    m_pendingOrderBar->setAttribute(Qt::WA_StyledBackground, true);
    QHBoxLayout *pendingRow = new QHBoxLayout(m_pendingOrderBar);
    pendingRow->setContentsMargins(10, 4, 10, 4);
    pendingRow->setSpacing(8);
    m_pendingOrderLabel = new QLabel(tr("1 笔订单待支付"));
    pendingRow->addWidget(m_pendingOrderLabel, 1);
    QPushButton *pendingPayPb = new QPushButton(tr("去支付"));
    pendingPayPb->setObjectName(QStringLiteral("primaryButton"));
    connect(pendingPayPb, &QPushButton::clicked, this, &MainWindow::requestPaymentPage);
    QPushButton *pendingPaidPb = new QPushButton(tr("我已完成支付"));
    connect(pendingPaidPb, &QPushButton::clicked, this, &MainWindow::clearPendingOrder);
    pendingRow->addWidget(pendingPaidPb);
    pendingRow->addWidget(pendingPayPb);
    m_pendingOrderBar->hide();
    resultLayout->addWidget(m_pendingOrderBar);

    // 提交/候选中被用户中止时给出常驻提示与「查询待支付订单」入口。
    m_abortBanner = new QFrame;
    m_abortBanner->setObjectName(QStringLiteral("warningBanner"));
    m_abortBanner->setAttribute(Qt::WA_StyledBackground, true);
    QHBoxLayout *abortRow = new QHBoxLayout(m_abortBanner);
    abortRow->setContentsMargins(10, 4, 10, 4);
    abortRow->setSpacing(8);
    QLabel *abortLabel = new QLabel(tr("提交已中止，可能已生成待支付订单，请到 12306 待支付订单核对"));
    abortLabel->setWordWrap(true);
    abortRow->addWidget(abortLabel, 1);
    QPushButton *abortQueryPb = new QPushButton(tr("查询待支付订单"));
    connect(abortQueryPb, &QPushButton::clicked, this, [this]() {
        launchPayQuery(m_pendingOrderCandidate);
    });
    QPushButton *abortClosePb = new QPushButton(tr("关闭"));
    connect(abortClosePb, &QPushButton::clicked, this, [this]() {
        if (m_noticeCenter != nullptr) {
            m_noticeCenter->setActive(m_abortBanner, false);
        }
    });
    abortRow->addWidget(abortClosePb);
    abortRow->addWidget(abortQueryPb);
    m_abortBanner->hide();
    resultLayout->addWidget(m_abortBanner);

    // 自动冻结车次的常驻提示与「查看/解冻」直达入口。
    m_frozenBanner = new QFrame;
    m_frozenBanner->setObjectName(QStringLiteral("warningBanner"));
    m_frozenBanner->setAttribute(Qt::WA_StyledBackground, true);
    QHBoxLayout *frozenRow = new QHBoxLayout(m_frozenBanner);
    frozenRow->setContentsMargins(10, 4, 10, 4);
    frozenRow->setSpacing(8);
    m_frozenBannerLabel = new QLabel;
    m_frozenBannerLabel->setWordWrap(true);
    frozenRow->addWidget(m_frozenBannerLabel, 1);
    QPushButton *frozenClosePb = new QPushButton(tr("关闭"));
    connect(frozenClosePb, &QPushButton::clicked, this, [this]() {
        m_frozenNoticeExpiresAtMs = 0;
        if (m_noticeCenter != nullptr) {
            m_noticeCenter->setActive(m_frozenBanner, false);
        }
    });
    QPushButton *frozenManagePb = new QPushButton(tr("查看/解冻"));
    connect(frozenManagePb, &QPushButton::clicked, frozenTrainDialog, &FrozenTrainDialog::show);
    frozenRow->addWidget(frozenClosePb);
    frozenRow->addWidget(frozenManagePb);
    m_frozenBanner->hide();
    resultLayout->addWidget(m_frozenBanner);

    m_inlinePromptView = new app::InlinePromptView(
        inlinePrompt, inlinePromptLabel, inlineAcceptPb, inlineCancelPb, inlineRetryPb, this);
    m_inlinePromptView->setRejectHook([this]() {
        if (m_grab != nullptr) {
            m_grab->rejectPendingConfirmation();
        }
    });
    connect(m_inlinePromptView, &app::InlinePromptView::errorDismissed, this, [this]() {
        // 用户关闭错误条/查看日志/点重试时清除“抢票失败”终态。
        m_flowFailure = false;
        refreshFlowState();
    });
    connect(m_inlinePromptView, &app::InlinePromptView::reloginRequested, this, [this]() {
        // 仅会话失效类别才跳登录；其余类别由 retryActionRequested 处理。
        if (m_lastFailureCategory == core::FailureCategory::SessionExpired && m_session != nullptr) {
            m_session->showLogin();
        }
    });
    connect(m_inlinePromptView, &app::InlinePromptView::retryActionRequested, this, [this]() {
        if (m_lastFailureCategory == core::FailureCategory::Transient) {
            // 瞬时失败用当前条件重新发起抢票（仍走统一校验与确认流程）。
            toggleGrabWithValidation();
        }
    });
    connect(m_inlinePromptView, &app::InlinePromptView::logRequested, this, [this]() {
        if (m_logDock != nullptr) {
            m_logDock->focusErrorLogs();
        }
        if (m_logDockWidget != nullptr) {
            m_logDockWidget->show();
            m_logDockWidget->raise();
        }
    });

    // 横幅自带停止/取消按钮，窄窗折叠抢票清单后仍有唯一停止入口。
    QFrame *grabBannerBar = new QFrame;
    grabBannerBar->setObjectName(QStringLiteral("grabBannerBar"));
    QHBoxLayout *grabBannerLayout = new QHBoxLayout(grabBannerBar);
    grabBannerLayout->setContentsMargins(0, 0, 0, 0);
    grabBannerLayout->setSpacing(6);
    QLabel *grabBanner = new QLabel(grabBannerBar);
    grabBanner->setObjectName(QStringLiteral("grabBanner"));
    grabBanner->setWordWrap(true);
    grabBanner->hide();
    QPushButton *grabBannerStop = new QPushButton(grabBannerBar);
    grabBannerStop->setObjectName(QStringLiteral("dangerButton"));
    grabBannerStop->setFixedHeight(app::ui::kCompactButtonHeight);
    grabBannerStop->hide();
    grabBannerLayout->addWidget(grabBanner, 1);
    grabBannerLayout->addWidget(grabBannerStop);
    grabBannerBar->hide();
    resultLayout->addWidget(grabBannerBar);
    m_grabBannerPresenter = new app::GrabBannerPresenter(grabBanner, this);
    m_grabBannerPresenter->setActionButton(
        grabBannerStop,
        [this]() { requestStopGrab(); },
        tr("取消排队"), tr("停止抢票"), grabBannerBar);
    m_grabBannerPresenter->setStateProvider(
        [this]() { return m_grab != nullptr && m_grab->isActive(); },
        [this]() { return m_grab != nullptr && m_grab->isPending(); },
        [this]() { return m_grab != nullptr ? m_grab->pendingRemainingSecs() : 0; },
        [this]() {
            return m_grab != nullptr
                ? m_grab->pendingTarget().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                : QString();
        });
    m_grabBannerPresenter->setFlowBusyProvider(
        [this]() { return isTicketFlowBusy(); });
    m_grabBannerPresenter->setNextPollProvider(
        [this]() { return m_grab != nullptr ? m_grab->nextPollText() : QString(); });

    // 所有结果区横幅统一注册到通知中心，按优先级最多占 2 个槽位，
    // 其余折叠为「还有 N 条提醒」；1 秒节拍刷新 TTL 与冻结剩余秒数。
    m_noticeOverflowLabel = new QLabel(this);
    m_noticeOverflowLabel->setObjectName(QStringLiteral("noticeOverflowLabel"));
    m_noticeOverflowLabel->setWordWrap(true);
    m_noticeOverflowLabel->hide();
    resultLayout->addWidget(m_noticeOverflowLabel);
    m_noticeCenter = new app::ResultNoticeCenter(m_noticeOverflowLabel, this);
    m_noticeCenter->registerNotice(inlinePrompt, app::ResultNoticeCenter::Blocking,
                                   [inlinePrompt]() { return !inlinePrompt->isHidden(); });
    m_noticeCenter->registerNotice(grabBannerBar, app::ResultNoticeCenter::GrabRunning,
                                   [grabBanner]() { return !grabBanner->isHidden(); });
    m_noticeCenter->registerNotice(m_successBanner, app::ResultNoticeCenter::SuccessOrPendingPay);
    m_noticeCenter->registerNotice(m_pendingOrderBar, app::ResultNoticeCenter::SuccessOrPendingPay);
    m_noticeCenter->registerNotice(m_abortBanner, app::ResultNoticeCenter::Abort);
    m_noticeCenter->registerNotice(m_frozenBanner, app::ResultNoticeCenter::Frozen,
                                   [this]() {
                                       return m_frozenNoticeExpiresAtMs
                                           > QDateTime::currentMSecsSinceEpoch();
                                   });
    // 确认/错误条与抢票横幅由各自 presenter 直接 show/hide，必须同步 active，
    // 否则通知中心每秒 refresh 会把未登记 active 的控件隐藏，表现为确认条闪没或不显示。
    connect(m_inlinePromptView, &app::InlinePromptView::visibilityChanged,
            this, [this, inlinePrompt](bool visible) {
                if (m_noticeCenter != nullptr) {
                    m_noticeCenter->setActive(inlinePrompt, visible);
                }
            });
    connect(m_grabBannerPresenter, &app::GrabBannerPresenter::visibilityChanged,
            this, [this, grabBannerBar](bool visible) {
                if (m_noticeCenter != nullptr) {
                    m_noticeCenter->setActive(grabBannerBar, visible);
                }
            });
    m_noticeCenter->registerNotice(m_notificationHintLabel,
                                   app::ResultNoticeCenter::HistoryHint);
    QTimer *noticeTick = new QTimer(this);
    noticeTick->setInterval(1000);
    connect(noticeTick, &QTimer::timeout, this, [this]() {
        if (m_noticeCenter == nullptr) {
            return;
        }
        // 冻结提示按剩余秒数更新，到期后由 predicate 自动收起。
        if (m_frozenBannerLabel != nullptr && m_frozenNoticeExpiresAtMs > 0) {
            const qint64 left = (m_frozenNoticeExpiresAtMs - QDateTime::currentMSecsSinceEpoch()) / 1000;
            if (left <= 0) {
                m_frozenNoticeExpiresAtMs = 0;
                m_frozenNoticeShownSeconds = -1;
                m_frozenBannerLabel->clear();
            } else if (left != m_frozenNoticeShownSeconds) {
                // 只在剩余秒数实际变化时重写文案，避免每秒无条件 setText 触发布局。
                m_frozenNoticeShownSeconds = left;
                m_frozenBannerLabel->setText(
                    tr("车次冻结中，剩余 %1 秒（可在「查看/解冻」中管理）").arg(left));
            }
        }
        m_noticeCenter->refresh();
    });
    noticeTick->start();

    resultLayout->addWidget(m_table->viewHost(), 1);

    // 结果被筛选过滤掉车次时常驻提示，写明隐藏趟数与具体条件，
    // 并给"调整"链接直达独立筛选对话框；由 present() 的返回值驱动显隐与文案。
    m_filterAppliedLabel = new QLabel(tr("筛选条件已应用"));
    m_filterAppliedLabel->setObjectName(QStringLiteral("filterAppliedLabel"));
    m_filterAppliedLabel->setAlignment(Qt::AlignCenter);
    m_filterAppliedLabel->setTextFormat(Qt::RichText);
    m_filterAppliedLabel->setOpenExternalLinks(false);
    // “调整”链接键盘可达（Tab 聚焦 + 回车激活）。
    m_filterAppliedLabel->setTextInteractionFlags(Qt::LinksAccessibleByKeyboard
                                                  | Qt::TextBrowserInteraction);
    m_filterAppliedLabel->setFocusPolicy(Qt::TabFocus);
    connect(m_filterAppliedLabel, &QLabel::linkActivated, this,
            [this](const QString &link) {
                if (link == QLatin1String("adjust")) {
                    showFilterDialog();
                }
            });
    m_filterAppliedLabel->hide();
    resultLayout->addWidget(m_filterAppliedLabel);

    m_splitter->addWidget(resultPanel);

    m_listPanel = new QWidget;
    m_listPanel->setObjectName(QStringLiteral("listPanel"));
    m_listPanel->setMinimumWidth(app::ui::kListPanelMinWidth);
    m_listPanel->setMaximumWidth(app::ui::kListPanelMaxWidth);
    QVBoxLayout *listLayout = new QVBoxLayout(m_listPanel);
    listLayout->setContentsMargins(12, 8, 12, 10);
    listLayout->setSpacing(6);

    QLabel *listTitle = new QLabel(tr("抢票清单"));
    listTitle->setObjectName(QStringLiteral("panelTitle"));
    listLayout->addWidget(listTitle);
    // #checklist 8 行最小高度需求约 290px，会把中央区最小高度顶到 533px，导致窗口总高
    // 800~837px 时底部 LogDock 被死死压在 ~211px。用可滚动容器承接清单网格，将其最小
    // 高度降到 140px（空间充足时不出现滚动条），底部主行动按钮留在滚动区外固定可见，
    // 无需抬高主窗口总高即可让日志 Dock 稳定拿到设定高度（默认约 280px）。
    QScrollArea *checklistScroll = new QScrollArea(m_listPanel);
    checklistScroll->setObjectName(QStringLiteral("listChecklistScroll"));
    checklistScroll->setWidgetResizable(true);
    checklistScroll->setFrameShape(QFrame::NoFrame);
    checklistScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    checklistScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    checklistScroll->setMinimumHeight(app::ui::kChecklistScrollMinHeight);
    checklistScroll->setWidget(m_selection->widget());
    listLayout->addWidget(checklistScroll, 1);

    QFrame *separator = new QFrame;
    separator->setObjectName(QStringLiteral("listSeparator"));
    separator->setFrameShape(QFrame::HLine);
    separator->setFrameShadow(QFrame::Plain);
    listLayout->addWidget(separator);
    listLayout->addWidget(grabTicketPb);
    listLayout->addWidget(playMusicPb);

    m_splitter->addWidget(m_listPanel);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 0);
    m_splitter->setHandleWidth(app::ui::kSplitterHandleWidth);
    m_splitter->setSizes({app::ui::kSplitterDefaultResultWidth,
                          app::ui::kSplitterDefaultListWidth});
    // 分隔条命中区、tooltip/无障碍名称与双击复位。
    for (int i = 1; i < m_splitter->count(); ++i) {
        if (QSplitterHandle *handle = m_splitter->handle(i)) {
            handle->setToolTip(tr("拖动调整表格与抢票清单宽度；双击复位"));
            handle->setAccessibleName(tr("调整结果表格与抢票清单宽度"));
            handle->installEventFilter(this);
        }
    }

    QVBoxLayout *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(topBar);
    root->addWidget(queryBar);
    root->addWidget(m_splitter, 1);
    setCentralWidget(central);

    // 轻提示挂在中央区，浮在内容上方；队列与 4 秒收口归 ToastPresenter。
    QLabel *toast = new QLabel(central);
    toast->setObjectName(QStringLiteral("toast"));
    toast->setAlignment(Qt::AlignCenter);
    toast->setWordWrap(true);
    // 需要接收"重试/查看日志"链接点击，不能再对鼠标透明。
    toast->setOpenExternalLinks(false);
    toast->hide();
    m_toastPresenter = new app::ToastPresenter(toast, central, this);
    connect(m_toastPresenter, &app::ToastPresenter::linkActivated, this,
            [this](const QString &link) {
                if (link == QStringLiteral("retry")) {
                    queryTicket();
                } else if (link == QStringLiteral("retry-payment")) {
                    requestPaymentPage();
                } else if (link == QStringLiteral("log")) {
                    if (m_logDock != nullptr) {
                        m_logDock->focusErrorLogs();
                    }
                    if (m_logDockWidget != nullptr) {
                        m_logDockWidget->show();
                        m_logDockWidget->raise();
                    }
                }
            });

    // 传输层空闲超时 10s；再加 5s 余量覆盖解析与排队。看门狗已随查询轮次
    // 收进 QuerySessionController（默认 15000ms），窗口不再持有定时器。
}

void MainWindow::clampToScreen()
{
    // 恢复的几何可能来自更大的显示器或已被移走的屏幕；只保证窗口
    // 左上角与尺寸落在某个可用工作区里，不改变用户上次的尺寸与位置偏好。
    QScreen *screen = QGuiApplication::screenAt(frameGeometry().center());
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    if (screen == nullptr) {
        return;
    }
    const QRect avail = screen->availableGeometry();
    QRect geo = frameGeometry();
    const int maxW = qMax(320, avail.width());
    const int maxH = qMax(240, avail.height());
    if (geo.width() > maxW) {
        geo.setWidth(maxW);
    }
    if (geo.height() > maxH) {
        geo.setHeight(maxH);
    }
    if (geo.right() > avail.right()) {
        geo.moveRight(avail.right());
    }
    if (geo.bottom() > avail.bottom()) {
        geo.moveBottom(avail.bottom());
    }
    if (geo.left() < avail.left()) {
        geo.moveLeft(avail.left());
    }
    if (geo.top() < avail.top()) {
        geo.moveTop(avail.top());
    }
    if (geo != frameGeometry()) {
        setGeometry(geo);
    }
}

void MainWindow::restoreUiState()
{
    // UI 状态键统一注册，读写都经 ConfigService；键名与旧 QSettings
    // group/key 完全一致，老配置无需迁移。
    const QByteArray geometry = m_configService.value(core::kMainWindowGeometry).toByteArray();
    if (!geometry.isEmpty()) {
        // 恢复上次的几何后只做屏幕内钳制，不再 move() 覆盖用户位置。
        restoreGeometry(geometry);
        clampToScreen();
    } else {
        // 首次启动：按可用工作区（去掉任务栏）算安全尺寸，小屏直接最大化。
        QScreen *screen = QGuiApplication::primaryScreen();
        if (screen != nullptr) {
            const QRect avail = screen->availableGeometry();
            const int w = qMin(1200, avail.width() - 40);
            const int h = qMin(800, avail.height() - 40);
            if (w < 640 || h < 480) {
                showMaximized();
            } else {
                resize(w, h);
                move(avail.x() + (avail.width() - w) / 2,
                     avail.y() + (avail.height() - h) / 2);
            }
        } else {
            resize(QSize(1200, 800));
        }
    }
    const QByteArray splitterState = m_configService.value(core::kMainWindowSplitter).toByteArray();
    if (m_splitter != nullptr && !splitterState.isEmpty()) {
        m_splitter->restoreState(splitterState);
    }
    if (m_table != nullptr) {
        if (m_configService.contains(core::kMainWindowDetailColumns)) {
            m_table->setDetailMode(m_configService.value(core::kMainWindowDetailColumns).toBool());
        }
        // 表头宽度与排序列最后恢复：setDetailMode 会套默认宽度，
        // 之后再用 saveState 覆盖成用户上次拖动/点击的结果。
        m_table->restoreHeaderState(
            m_configService.value(core::kMainWindowTableHeader).toByteArray());
    }
    if (m_logDockWidget != nullptr) {
        // 默认显示运行日志：value() 在键不存在时回落到 schema 默认值 true；
        // 用户上次主动关掉则由 saveUiState() 写入的 false 尊重其偏好。
        m_logUserVisible = m_configService.value(core::kMainWindowLogVisible, true).toBool();
        m_logDockWidget->setVisible(m_logUserVisible);
        if (m_logUserVisible) {
            // 默认 sizeHint 高度约 256px，旧窗口高度下又常被中央区压到约 211px；
            // 默认给到 280px（文本区约 214px，比 211px 多约 6 行空间又不挤压上方表格），
            // 用户仍可拖动分隔条自由调整。
            resizeDocks(QList<QDockWidget *>{m_logDockWidget},
                        QList<int>{app::ui::kLogDockDefaultDockHeight},
                        Qt::Vertical);
        }
    }
    if (m_listToggle != nullptr && m_configService.contains(core::kMainWindowListVisible)) {
        m_listUserVisible = m_configService.value(core::kMainWindowListVisible).toBool();
    }
    m_uiRestored = true;
    // 在几何恢复与偏好读入都完成后统一推导一次，收敛 restoreGeometry 触发的 resizeEvent。
    syncListPanelVisibility(false);
    refreshCdnStatus();
    if (m_query != nullptr) {
        m_query->setAutoRefresh(m_configService.value(core::kMainWindowAutoRefresh).toBool(),
                                m_configService.value(core::kMainWindowAutoRefreshSeconds).toInt());
    }
}

void MainWindow::setLogDockUserVisible(bool visible)
{
    // 只有明确的用户动作（菜单、dock 标题栏 X、dock 右键切换）才走到这里：
    // 偏好即时落盘，不依赖 closeEvent；dock 的 visibilityChanged 变化不反推偏好。
    m_logUserVisible = visible;
    // 已清除配置时只改界面状态，不再把旧偏好写回磁盘（重启后应回到默认）。
    if (!m_configCleared) {
        m_configService.setValue(core::kMainWindowLogVisible, visible);
    }
    if (m_logDockWidget == nullptr) {
        return;
    }
    if (m_logDockWidget->isVisible() != visible) {
        m_logDockWidget->setVisible(visible);
    }
    // 启动时 logVisible=false 会绕过 restoreUiState 的 resizeDocks；
    // 手动展开时若仍是旧默认小高度（<240px），兜底拉到 280px。
    if (visible && m_logDockWidget->height() < app::ui::kLogDockMinDockHeight) {
        resizeDocks(QList<QDockWidget *>{m_logDockWidget},
                    QList<int>{app::ui::kLogDockDefaultDockHeight},
                    Qt::Vertical);
    }
}

void MainWindow::saveUiState()
{
    // 已清除配置时本轮不再回写 UI 偏好：清除后用户通常直接重启，
    // 退出时的 saveUiState 会把几何/自动刷新/日志与清单显示等旧偏好重新落盘。
    if (m_configCleared) {
        return;
    }
    // 与 restoreUiState 共用同一份注册键，写入也只经 ConfigService。
    m_configService.setValue(core::kMainWindowGeometry, saveGeometry());
    if (m_splitter != nullptr) {
        m_configService.setValue(core::kMainWindowSplitter, m_splitter->saveState());
    }
    if (m_table != nullptr) {
        m_configService.setValue(core::kMainWindowDetailColumns, m_table->isDetailMode());
        m_configService.setValue(core::kMainWindowTableHeader, m_table->saveHeaderState());
    }
    if (m_logDockWidget != nullptr) {
        // 记用户偏好而不是当前 isVisible()：支付结局/查看日志链接会把 dock 临时
        // 展开，存瞬时状态会把用户上次主动关掉的偏好覆盖成"开启"而丢失。
        m_configService.setValue(core::kMainWindowLogVisible, m_logUserVisible);
    }
    if (m_listToggle != nullptr) {
        // 记用户的偏好而不是"窄窗口临时折叠"的瞬时状态。
        m_configService.setValue(core::kMainWindowListVisible, m_listUserVisible);
    }
    if (m_query != nullptr) {
        m_configService.setValue(core::kMainWindowAutoRefresh, m_query->autoRefreshEnabled());
        m_configService.setValue(core::kMainWindowAutoRefreshSeconds, m_query->autoRefreshSeconds());
    }
}

void MainWindow::createUiComponent()
{
    QAction *action;
    QMenu *menu;

    menu = menuBar()->addMenu(tr("&文件"));

    // 全局清除配置：替代原设置对话框里“按页恢复默认值”（那一实现会重建页面，
    // 触发候选页 lambda 解引用已销毁控件）。这里一次性清除全部持久化配置，
    // 含账号与凭据，重启后生效；确认框默认焦点在“取消”。
    m_clearConfigAction = new QAction(tr("清除配置"), this);
    action = m_clearConfigAction;
    action->setStatusTip(tr("清除所有已保存的配置并恢复默认值"));
    connect(action, &QAction::triggered, this, [this]() {
        // 抢票中/定时等待中不允许清除配置：动作在状态变化时已被禁用，
        // 这里再兜底拦一次（快捷键或程序化触发也不会真的清掉正在用的配置）。
        if (m_grab != nullptr && m_grab->isActive()) {
            showToast(core::FeedbackMessage{
                tr("抢票进行中或定时抢票等待中，不能清除配置，请先停止抢票"),
                core::FeedbackSeverity::Warning, false});
            return;
        }
        QMessageBox box(QMessageBox::Warning, tr("清除配置"),
                        tr("将清除所有已保存的配置（含账号与凭据），所有设置恢复默认值。\n"
                           "此操作不可撤销，确定继续吗？"),
                        QMessageBox::NoButton, this);
    // macOS 默认使用原生 NSAlert：不遵循 QSS，也不含 qt_msgbox_label/可点击按钮，
    // 统一走 Qt Widget 对话框，保证跨平台样式与外链、自动化交互一致。
    box.setOption(QMessageBox::Option::DontUseNativeDialog);
        QPushButton *cancelPb = box.addButton(tr("取消"), QMessageBox::RejectRole);
        QPushButton *clearPb = box.addButton(tr("清除配置"), QMessageBox::DestructiveRole);
        cancelPb->setAutoDefault(false);
        clearPb->setAutoDefault(false);
        box.setDefaultButton(cancelPb);
        box.exec();
        if (box.clickedButton() != clearPb) {
            return;
        }
        if (!m_configService.clearAll()) {
            // 典型场景：程序被沙箱/安全软件以受限令牌启动，注册表只读，QSettings 退化
            // 成只读后 clear() 什么也删不掉。必须明确报错，不能弹"已清除"骗用户重启。
            const QString failed = tr("清除配置失败：程序无权写入系统配置存储，请确认没有在受限或沙箱环境中运行后重试");
            showToast(core::FeedbackMessage{failed, core::FeedbackSeverity::Error, false});
            statusBar()->showMessage(failed, 8000);
            return;
        }
        m_configCleared = true;
        // 查询面板的选站历史单独持久化：清掉内存计数并删除盘上条目，
        // 否则析构兜底提交会把旧记录写回磁盘。
        if (m_query != nullptr) {
            m_query->handleConfigCleared();
        }
        showToast(core::FeedbackMessage{tr("已清除全部配置，重启后生效"), core::FeedbackSeverity::Info, false});
        statusBar()->showMessage(tr("已清除全部配置，重启后生效"), 8000);
    });
    menu->addAction(action);

    /*
    action = new QAction(tr("&注销..."), this);
    action->setStatusTip(tr("注销登录"));
    connect(action, &QAction::triggered, this, &MainWindow::logout);
    menu->addAction(action);
    */

    action = new QAction(tr("&退出…"), this);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    action->setStatusTip(tr("退出程序"));
    connect(action, &QAction::triggered, this, &MainWindow::close);
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&操作"));

    action = new QAction(tr("&查询"), this);
    action->setShortcut(QKeySequence(Qt::Key_F5));
    action->setStatusTip(tr("按当前条件查询余票（F5）"));
    connect(action, &QAction::triggered, this, &MainWindow::queryTicket);
    menu->addAction(action);

    action = new QAction(tr("开始/停止抢票"), this);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    action->setStatusTip(tr("开始或停止抢票（Ctrl+Enter）"));
    connect(action, &QAction::triggered, this, &MainWindow::toggleGrabWithValidation);
    menu->addAction(action);

    action = new QAction(tr("聚焦出发站"), this);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F));
    action->setStatusTip(tr("把焦点移到出发站输入框（Ctrl+F）"));
    connect(action, &QAction::triggered, m_query, &app::QueryPanel::focusFromStation);
    menu->addAction(action);

    // 起售查询与冻结车次统一收在「操作」菜单（原生菜单栏是唯一完整目录）。
    action = new QAction(tr("起售查询"), this);
    action->setStatusTip(tr("查询各车站的起售时间"));
    connect(action, &QAction::triggered, selltimeDialog, &SellTimeQueryDialog::show);
    menu->addAction(action);

    action = new QAction(tr("冻结车次"), this);
    action->setStatusTip(tr("查看与解冻被自动冻结的车次"));
    connect(action, &QAction::triggered, frozenTrainDialog, &FrozenTrainDialog::show);
    menu->addAction(action);

    // 目录下载失败时提供显式重试入口。
    action = new QAction(tr("重新获取车站目录"), this);
    action->setStatusTip(tr("重新下载 12306 车站目录"));
    connect(action, &QAction::triggered, this, &MainWindow::retryStationDirectory);
    menu->addAction(action);

    menu->addSeparator();

    action = new QAction(tr("&立即同步时间"), this);
    action->setStatusTip(tr("立即从指定的时间服务器同步时间"));
    connect(action, &QAction::triggered, this, &MainWindow::manualSyncTime);
    menu->addAction(action);

    // 菜单与横幅/Toast 共用同一条支付查询入口，忙态与 12s 超时统一收敛。
    const auto triggerPayQuery = [this](bool candidate) { launchPayQuery(candidate); };
    action = new QAction(tr("&支付未支付的订单"), this);
    action->setStatusTip(tr("支付未支付的订单"));
    connect(action, &QAction::triggered, this, [triggerPayQuery]() { triggerPayQuery(false); });
    menu->addAction(action);

    action = new QAction(tr("&支付未支付的候补订单"), this);
    action->setStatusTip(tr("支付未支付的候补订单"));
    connect(action, &QAction::triggered, this, [triggerPayQuery]() { triggerPayQuery(true); });
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&显示"));

    action = new QAction(tr("运行日志"), this);
    action->setCheckable(true);
    action->setChecked(m_logUserVisible);
    // triggered 只在用户点菜单时发；setChecked 回写勾选不会触发它。
    // 程序性显隐（临时查看日志、主窗口最小化联动）不会误改用户偏好。
    connect(action, &QAction::triggered, this, [this](bool visible) {
        setLogDockUserVisible(visible);
    });
    // dock 自带右键菜单的显隐切换同样是明确的用户动作，与菜单 action 双向同步偏好。
    connect(m_logDockWidget->toggleViewAction(), &QAction::triggered, this,
            [this](bool visible) { setLogDockUserVisible(visible); });
    connect(m_logDockWidget, &QDockWidget::visibilityChanged, this,
            [action](bool visible) {
                // 只同步勾选显示；dock 的显隐还会被最小化、拖动/拆装、临时查看日志
                // 改变，不能用来推断用户偏好。
                action->setChecked(visible);
            });
    menu->addAction(action);

    action = new QAction(tr("显示全部席别列"), this);
    action->setCheckable(true);
    action->setChecked(m_table != nullptr && m_table->isDetailMode());
    connect(action, &QAction::toggled, m_table, &app::TrainTableController::setDetailMode);
    menu->addAction(action);

    menu->addSeparator();

    action = new QAction(tr("&历史提交…"), this);
    action->setStatusTip(tr("查看历史提交记录"));
    connect(action, &QAction::triggered, m_logDock, &LogDock::showHistoryDialog);
    menu->addAction(action);

    action = new QAction(tr("&设置…"), this);
    action->setStatusTip(tr("打开设置界面"));
    connect(action, &QAction::triggered, settingDialog, &SettingDialog::show);
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&统计"));

    action = new QAction(tr("异常…"), this);
    action->setStatusTip(tr("显示异常统计图"));
    connect(action, &QAction::triggered, statChart, &BarChartView::show);
    menu->addAction(action);

    action = new QAction(tr("时延…"), this);
    action->setStatusTip(tr("显示时延统计图"));
    connect(action, &QAction::triggered, delayChart, &LineChartView::show);
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&帮助"));

#if UPDATE_CHECK_ENABLED
    action = new QAction(tr("检查更新…"), this);
    action->setStatusTip(tr("立即检查是否有新版本"));
    connect(action, &QAction::triggered, this, [this]() {
        if (m_executor != nullptr && m_supportService != nullptr) {
            m_executor->post([support = m_supportService]() { support->checkUpdate(); });
        }
    });
    menu->addAction(action);
#endif
    action = new QAction(tr("在线帮助…"), this);
    action->setStatusTip(tr("跳转到在线页面查看帮助"));
    connect(action, &QAction::triggered, this, &MainWindow::onlineHelp);
    menu->addAction(action);
    action = new QAction(tr("关于…"), this);
    action->setStatusTip(tr("显示版本信息"));
    connect(action, &QAction::triggered, this, &MainWindow::about);
    menu->addAction(action);
    action = new QAction(tr("关于Qt…"), this);
    action->setStatusTip(tr("显示Qt版本信息"));
    connect(action, &QAction::triggered, qApp, &QApplication::aboutQt);
    menu->addAction(action);
}

void MainWindow::syncTime()
{
    if ((*m_config).generalSetting.autoSyncServerTime) {
        // 自动路径：偏差上限更严（回拨窗口只有 5 分钟），且场景在发请求时就定下来。
        ntp.setSyncMode(core::ClockSyncMode::Automatic);
        ntp.syncTime((*m_config).generalSetting.timeServer);
    }
}

void MainWindow::manualSyncTime()
{
    // 手动同步是用户的明确意图，不受“同步服务器时间”开关影响。
    const QString server = (*m_config).generalSetting.timeServer;
    if (server.isEmpty()) {
        formatOutput(tr("未配置时间服务器，无法同步时间"));
        return;
    }
    // 手动路径：用户本人发起，回拨窗口放宽到 1 小时（仍然封顶）。
    ntp.setSyncMode(core::ClockSyncMode::Manual);
    ntp.syncTime(server);
}


// 处理查询余票返回结果
void MainWindow::retryStationDirectory()
{
    // 3 秒内不重复发起目录拉取；查询失败或菜单点击共用此节流入口。
    if (!m_stationDirRetryClock.isValid() || m_stationDirRetryClock.elapsed() >= 3000) {
        m_stationDirRetryClock.restart();
        showToast({tr("正在重新获取车站目录…"), core::FeedbackSeverity::Info, false});
        m_executor->post([query = m_queryService]() { query->leftTicketInit(); });
    }
}

void MainWindow::setStationNameCompleter(const StationDirectory &directory)
{
    if (directory.isEmpty()) {
        // 车站目录为空会让用户"搜不到站名"：这是他看得见的问题，必须进日志栏。
        formatOutput(tr("车站目录为空，站点补全不会生效，请稍后重试或手动填写车站代码"));
        return;
    }
    // 解析与码表安装都在 net 层完成，这里只消费同一份值类型。
    m_stationDir = directory;
    m_query->installCompleters(m_stationDir);
    selltimeDialog->setCompleter(m_query->createCompleter(selltimeDialog));
}

bool MainWindow::hasStationNameCompleter()
{
    return m_query->hasCompleter();
}

void MainWindow::requestPaymentPage()
{
    // 去支付按钮与 Toast“重试（支付页）”共用同一入口，防止重试错查余票。
    launchPayQuery(m_lastTicketedKind == core::notify::TicketedKind::Candidate);
}

void MainWindow::launchPayQuery(bool candidate)
{
    // 忙时静默 return 会让人以为点击无效；统一给可见提示。
    if (m_payQueryBusy) {
        const QString hint = tr("已有支付查询进行中，请稍候…");
        showToast({hint, core::FeedbackSeverity::Info, false});
        statusBar()->showMessage(hint, 3000);
        return;
    }
    if (m_executor == nullptr || m_payService == nullptr) {
        QDesktopServices::openUrl(QUrl(_("https://kyfw.12306.cn/otn/order/queryOrder")));
        return;
    }
    m_payQueryBusy = true;
    m_payQueryRound = m_payQueryRound + 1;
    if (m_successBannerPayPb != nullptr) {
        m_successBannerPayPb->setEnabled(false);
        m_successBannerPayPb->setText(tr("获取支付页…"));
    }
    // 菜单路径同样启表：12s 内无 paymentPageReady / paymentFinished 即收口忙态并给重试。
    if (m_payPageTimer != nullptr) {
        m_payPageTimer->start();
    }
    const QString hint = candidate ? tr("正在获取候补待支付订单…") : tr("正在获取待支付订单…");
    showToast({hint, core::FeedbackSeverity::Info, false});
    statusBar()->showMessage(hint, 8000);
    m_executor->post([pay = m_payService, candidate]() {
        if (candidate) {
            pay->cqueryQueue();
        } else {
            pay->queryNoCompleteOrder();
        }
    });
}

void MainWindow::toggleGrabWithValidation()
{
    if (m_grab == nullptr) {
        return;
    }
    // 已在抢票/排队时，点击就是停止；提交/候选中需二次确认。
    if (m_grab->isActive()) {
        requestStopGrab();
        return;
    }
    // 与查询//自动刷新共用同一套出发/到达站与三字码校验，避免抢票入口绕过校验空转。
    if (m_query != nullptr && !m_query->prepareQueryCondition()) {
        // 校验失败保留上一轮非空结果（字段标红与提示已由 prepareQueryCondition 给出），
        // 不再 setQueryError 清表导致右侧清单与表格失配。
        if (m_table != nullptr) {
            m_table->settleResultTableOnFailure(tr("站名无效或站点目录尚未就绪，请检查后重试"));
        }
        statusBar()->showMessage(tr("站名校验未通过，已保留上次查询结果"), 5000);
        return;
    }
    m_grab->toggle();
}

void MainWindow::queryTicket()
{
    // 按触发来源区分手动、自动刷新与抢票轮询，后台拍不抢焦点、不闪主按钮。
    const bool autoRefresh = m_autoRefreshQuery;
    const bool grabPoll = m_grabPollQuery;
    m_autoRefreshQuery = false;
    const bool background = autoRefresh || grabPoll;
    // 手动查询统一入口提交编辑中的站名并校验两站三字码；
    // 目录未就绪与用户输入错误分别提示，绝不按旧站码发查询。
    // 自动刷新遇到未提交/校验失败的站名草稿时跳过本拍，不悄悄按旧站名查询。
    if (background && m_query != nullptr
        && (m_query->isEditingStation() || m_query->hasUncommittedStationDraft())) {
        if (autoRefresh) {
            m_query->setRefreshHint(tr("站名未确认，已暂停"));
        }
        return;
    }
    if (m_query != nullptr && !m_query->prepareQueryCondition(!background)) {
        // 目录仍为空时自动重试拉取（节流），不再永远停在「请稍候重试」。
        if (m_stationDir.isEmpty() || !hasStationNameCompleter()) {
            retryStationDirectory();
        }
        // 自动刷新遇到无效草稿时静默跳过本拍；手动查询保留非空旧结果。
        if (!background && m_table != nullptr) {
            m_table->settleResultTableOnFailure(tr("站名无效或站点目录尚未就绪，请检查后重试"));
            statusBar()->showMessage(tr("站名校验未通过，已保留上次查询结果"), 5000);
        }
        return;
    }
    const UserConfig &uc = (*m_config).getUserConfig();
    // 新一轮查询（或校验失败）先收起上一轮的筛选提示；终态失败横幅只在手动查询时收起，
    // 自动刷新/抢票轮询不得清掉它。
    if (m_filterAppliedLabel != nullptr) {
        m_filterAppliedLabel->hide();
    }
    if (!background) {
        hideInlineError();
    }

    if (!uc.staFromCode.isEmpty() && !uc.staToCode.isEmpty()) {
        // 单飞占位 / 代次推进 / 看门狗启表都由 QuerySessionController 在 beginRound
        // 内按序完成：先同步 claim 成功才推进代次，否则被丢弃的请求会把在途结果
        // "作废"（活锁）。isTicketFlowBusy 属订单流程，仍由窗口先挡一道。
        const quint64 generation = isTicketFlowBusy() ? 0 : m_querySession.beginRound();
        if (generation != 0) {
            // 发起查询时就把这一轮要用的选择/配置冻结成值：回包线程直接用它分析，
            // 不会在半路回读界面控件，也不需要 GUI 事后再通知一次。
            // 只有真正进入 Grabbing 才按抓票语义分析/下单。
            // Pending 期间手动查询（含 ）按普通余票查询处理，
            // 排队期绝不能因 canBooking>0 在预定时刻前下单。
            const bool grabbing = (m_grab != nullptr && m_grab->isGrabbing());
            // 冻结请求的全部输入交给纯函数构建；窗口只保留控件读取与 UI 副作用。
            // 一次性标志只由真正的抢票轮次消费：普通查询（含自动刷新）不得
            // 提前把"换条件后补查沿途车站"的机会吃掉。
            const bool requeryMidStation = grabbing && m_requeryMidStation;
            if (grabbing) {
                m_requeryMidStation = false;
            }
            auto input = app::buildQueryRequest(
                *m_config, buildSelectionContext(), generation, grabbing,
                m_appController->candidateSucceeded(), requeryMidStation);
            // 抢票自动拍按当前节拍收紧空闲传输超时（clamp(间隔+1s, 2.5s, 5s)），
            // 避免黑洞节点占住单飞名额满 10s 导致连续丢拍；手动查询仍用默认 10s。
            if (background && m_grab != nullptr) {
                input.transferTimeoutMs = qBound(2500, m_grab->currentIntervalMs() + 1000, 5000);
            }
            // 自动刷新与抢票轮询都是后台拍：结算后都要唤醒 GrabController 的完成驱动排程。
            m_lastRoundWasBackground = background;
            refreshFlowState();
            // 后台刷新/抢票轮询走轻量忙态，不把主按钮切成红色「停止查询」，
            // 也不禁用条件控件、不覆盖「更新于…」摘要。
            if (!background && !grabbing && m_resultSummary != nullptr) {
                m_resultSummary->setText(tr("查询中…"));
            }

            if (!background) {
                m_query->setQueryBusy(true);
            }
            if (grabbing) {
                m_query->setGrabPolling(true);
            }
            if (!background && !grabbing && m_table != nullptr) {
                m_table->setQueryPending();
            }

            // 代次登记已由控制器的 genSink 在 beginRound 内完成（更早发出的
            // 回包即使晚到也不会触发动作）；看门狗也在其中启动。
            m_executor->post([query = m_queryService, input]() { query->queryTicket(input); });
            if (m_grabBannerPresenter != nullptr) {
                m_grabBannerPresenter->noteRound();
            }
        } else if (!autoRefresh) {
            // 仅真实手动刷新/点击「刷新」被挡时弹 busyHint；
            // 抢票轮询与自动刷新被挡只落日志，不再刷屏「手动刷新已跳过」。
            if (grabPoll) {
                if (m_logBus != nullptr) {
                    m_logBus->post(tr("上一轮查询未完成，本轮抢票轮询延后"));
                }
            } else if (m_grab == nullptr || !m_grab->isGrabbing()) {
                const QString busyHint = (m_grab != nullptr && m_grab->isActive())
                                             ? tr("抢票轮询进行中，手动刷新已跳过，请稍后再试")
                                             : (m_querySession.roundActive()
                                                    ? tr("查询进行中，请稍候…")
                                                    : tr("当前查询流程繁忙，请稍候再试"));
                showToast({busyHint, core::FeedbackSeverity::Info, false});
                statusBar()->showMessage(busyHint, 3000);
            }
        }
    } else {
        formatOutput(_("出发站或到达站的站点识别码为空！"));
    }
}

void MainWindow::updateRefreshHint()
{
    // 自动刷新提示已由 AutoRefreshController 的 1Hz hintTextChanged 驱动，
    // 这里只保持窄入口兼容，不再读取窗口内的计时状态。
    if (m_autoRefresh != nullptr) {
        m_autoRefresh->setBusyState(m_grab != nullptr && m_grab->isActive(),
                                    m_querySession.roundActive());
    }
}

void MainWindow::noteGrabRoundFinished()
{
    if (!m_lastRoundWasBackground) {
        return;
    }
    m_lastRoundWasBackground = false;
    if (m_grab != nullptr) {
        m_grab->onRoundFinished();
    }
}

void MainWindow::finishQueryAsTimedOut()
{
    noteGrabRoundFinished();
    // 网络层在预期时间内没给出任何事实：界面解除忙态。
    // 推进代次、登记代次、投递 cancel 已由控制器的看门狗在 emit 前完成；
    // 空表时把占位切成超时错误态，非空表保留上一轮结果。
    if (m_table != nullptr) {
        m_table->settleResultTableOnFailure(tr("查询超时，请按 F5 重试"));
    }
    if (m_query != nullptr) {
        m_query->setQueryRetry(true);
        m_query->setQueryBusy(false);
    }
    if (m_filterAppliedLabel != nullptr) {
        m_filterAppliedLabel->hide();
    }
    refreshFlowState();
    if (m_resultSummary != nullptr) {
        m_resultSummary->setText(tr("查询超时，请点击「重试」或按 F5 重试"));
    }
    showToast({tr("查询超时"), core::FeedbackSeverity::Error, true});
}

void MainWindow::stopQuery()
{
    // 协议收口（停表 / 代次 / cancel）交给控制器；它 emit roundStopped 后
    // 由 finishQueryAsStopped 落界面。保持幂等：无在途轮次时 stopRound 仍安全。
    m_querySession.stopRound();
}

void MainWindow::finishQueryAsStopped(bool retry)
{
    noteGrabRoundFinished();
    if (m_query != nullptr) {
        m_query->setQueryRetry(retry);
        m_query->setQueryBusy(false);
    }
    refreshFlowState();
    // 只有用户主动停查询才提示"点击重试"；流程终止导致查询轮作废时保留
    // 原摘要（下单成功另有通知/日志），别覆盖成误导性的"查询已停止"。
    if (retry) {
        if (m_table != nullptr) {
            m_table->settleResultTableOnFailure(tr("查询已停止，请按 F5 重试"));
        }
        if (m_resultSummary != nullptr) {
            m_resultSummary->setText(tr("查询已停止，请点击「刷新」或按 F5 重试"));
        }
    }
}

bool MainWindow::isTicketFlowBusy() const
{
    return m_orderFlow->isBusy();
}

void MainWindow::switchTicketShowType()
{
    // 显示模式不进配置模型：没有键的"配置"既不会被 saveToStore 持久化，
    // 又会让快照携带界面状态，是双份真相。这里只改窗口自己的状态。
    m_showTicketPrice = !m_showTicketPrice;
    m_query->setShowPriceLabel(m_showTicketPrice);
    if (m_table != nullptr) {
        m_table->applyShowType(m_showTicketPrice);
    }
}





int MainWindow::compactWidthThreshold() const
{
    // 以当前字体相对默认界面字体的比例衡量缩放，而不是把字号除以写死的 14：
    // 10pt 中文字体的 fontMetrics().height() 可能只有 12~13px，写死 14 会把
    // 阈值凭空放大；同时查询条完整态的 minimumSizeHint()（约 1130px）含
    // 紧凑模式下会自动收纳的扩展项，加进阈值会让 1200/1366 宽窗口每次都被
    // 误判为窄窗并折叠清单，且与 setCompact() 形成相互依赖。
    const int baseFontHeight = QFontMetrics(QGuiApplication::font()).height();
    const int fontHeight = fontMetrics().height();
    const double fontScale = baseFontHeight > 0
        ? qMax(1.0, static_cast<double>(fontHeight) / static_cast<double>(baseFontHeight))
        : 1.0;
    const int em = qMax(8, fontMetrics().horizontalAdvance(QStringLiteral("汉")));
    return qMax(qRound(app::ui::kCompactThresholdBaseWidth * fontScale),
                em * app::ui::kCompactThresholdMinEm);
}

void MainWindow::syncListPanelVisibility(bool allowToast)
{
    // 统一由“窗口宽度 + 用户偏好”推导清单显隐，避免 restoreGeometry 期间
    // resizeEvent 与用户偏好回写顺序不一致。开关保持勾选表达用户偏好，
    // 窄窗折叠状态由文案/tooltip 显式呈现。
    // 紧凑阈值按字体相对默认字体的比例推导，避免固定像素在大字体下挤压。
    const int compactWidth = compactWidthThreshold();
    // 窄窗默认折叠，但用户可在顶栏显式展开；展开后顶栏主按钮自动让位。
    if (width() >= compactWidth) {
        m_listForceExpanded = false;
    }
    const bool compact = width() < compactWidth && !m_listForceExpanded;
    const bool wasPanelVisible = m_listPanel != nullptr && m_listPanel->isVisible();
    m_listAutoCollapsed = compact && m_listUserVisible;
    const bool listShouldShow = m_listUserVisible && !compact;

    if (m_listPanel != nullptr) {
        m_listPanel->setVisible(listShouldShow);
    }
    if (m_compactGrabPb != nullptr) {
        // 用逻辑显隐而不是 m_listPanel->isVisible()：restoreUiState() 期间主窗口
        // 尚未 show()，子部件 isVisible() 恒为 false，会让清单与顶栏按钮同时出现。
        m_compactGrabPb->setVisible(!listShouldShow);
    }
    if (m_listToggle != nullptr) {
        const QSignalBlocker blocker(m_listToggle);
        m_listToggle->setChecked(m_listUserVisible);
        m_listToggle->setText(m_listAutoCollapsed
                                  ? tr("抢票清单·已折叠（窄窗口）")
                                  : tr("抢票清单"));
        m_listToggle->setToolTip(
            m_listAutoCollapsed
                ? tr("窄窗口下已临时折叠抢票清单，点此可展开；窗口拉宽后自动恢复")
                : tr("显示/隐藏右侧抢票清单（窄窗口下自动临时折叠）"));
        m_listToggle->setAccessibleName(
            m_listAutoCollapsed
                ? tr("抢票清单在窄窗口下已折叠，点击展开")
                : tr("抢票清单显示开关"));
    }

    // 一次性 Toast：运行中用户把窗口拉窄触发了真实折叠时提示一次（每次会话最多一条），
    // 启动期 restoreGeometry 触发的窄窗不弹 Toast 打扰用户。
    // 注：按需求「开始抢票」「试听音乐」保留在右侧清单内，折叠时提示快捷键与菜单入口。
    if (allowToast && m_uiRestored && compact && m_listUserVisible
        && wasPanelVisible && !m_listCollapseToastShown && m_toastPresenter != nullptr) {
        m_listCollapseToastShown = true;
        showToast({tr("窄窗口已临时折叠右侧抢票清单；开始/停止抢票可按 Ctrl+Enter，"
                      "或使用「操作」菜单"),
                   core::FeedbackSeverity::Info, false});
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // 运行日志标题栏 X / 浮动窗关闭是明确的用户意图：只有 Close 才改偏好，
    // 最小化主窗口、拖动/拆装 dock 只发 Hide/visibilityChanged。
    if (event != nullptr && event->type() == QEvent::Close
        && watched == m_logDockWidget) {
        setLogDockUserVisible(false);
        return QMainWindow::eventFilter(watched, event);
    }
    // 双击分隔条复位默认分栏 {900, 320}。
    if (event != nullptr && event->type() == QEvent::MouseButtonDblClick
        && qobject_cast<QSplitterHandle *>(watched) != nullptr && m_splitter != nullptr) {
        m_splitter->setSizes({app::ui::kSplitterDefaultResultWidth,
                              app::ui::kSplitterDefaultListWidth});
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);

    // 窄窗口优先保证结果表格可读：临时折叠清单，但不改用户偏好。
    // 阈值随字体度量与查询条 sizeHint 变化，避免固定像素在大字体下挤压。
    const int compactWidth = compactWidthThreshold();
    // 查询行同步收纳：窄窗口保住车站输入与查询按钮，扩展项进"更多"菜单。
    if (m_query != nullptr) {
        m_query->setCompact(width() < compactWidth);
    }
    syncListPanelVisibility(true);

    if (m_toastPresenter != nullptr) {
        m_toastPresenter->relocate();
    }
}

void MainWindow::showToast(const core::FeedbackMessage &message)
{
    if (m_toastPresenter != nullptr) {
        m_toastPresenter->show(message);
    }
}

void MainWindow::showToastNow(const core::FeedbackMessage &message)
{
    if (m_toastPresenter != nullptr) {
        m_toastPresenter->showNow(message);
    }
}

void MainWindow::showInlineConfirmation(const QString &title, const QString &question,
                                        FlowPromptStyle style,
                                        const FlowConfirmation &onYes)
{
    if (m_inlinePromptView != nullptr) {
        m_inlinePromptView->showConfirmation(title, question, style, onYes);
    } else if (onYes) {
        onYes(false);
    }
}

void MainWindow::renderQueryResult(const core::TicketQueryResult &queryResult)
{
    if (m_table == nullptr) {
        return;
    }
    const app::TrainTablePresentInfo info = m_table->present(queryResult);
    if (m_resultSummary != nullptr) {
        m_resultSummary->setText(
            tr("更新于 %1 · 第 %2 次 · 显示 %3/%4 趟")
                .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")))
                .arg(m_queryCount)
                .arg(info.shown)
                .arg(info.total));
    }
    if (m_filterAppliedLabel != nullptr) {
        if (info.filtered) {
            const QString filters = info.activeFilters.isEmpty()
                ? tr("筛选条件")
                : info.activeFilters.join(QStringLiteral(" · "));
            // 去掉内联写死色，交由主题 QPalette::Link 统一着色。
            m_filterAppliedLabel->setText(
                tr("已隐藏 %1 趟：%2 · <a href=\"adjust\">调整</a>")
                    .arg(info.total - info.shown)
                    .arg(filters));
            m_filterAppliedLabel->setAccessibleName(
                tr("已隐藏 %1 趟：%2。按回车调整筛选条件")
                    .arg(info.total - info.shown).arg(filters));
            m_filterAppliedLabel->setVisible(true);
        } else {
            m_filterAppliedLabel->hide();
        }
    }
}

void MainWindow::showInlineError(const QString &title, const QString &message,
                                 bool terminalFlowFailure)
{
    if (m_inlinePromptView == nullptr) {
        return;
    }
    // 用户正在核对抢票确认条时，后台查询失败不得静默取消挂起确认；
    // 改走 toast + 状态栏，确认条与错误可并存。
    if (!terminalFlowFailure && m_inlinePromptView->hasPendingConfirmation()) {
        showToast({message, core::FeedbackSeverity::Error, false});
        statusBar()->showMessage(message, 8000);
        return;
    }
    m_inlinePromptView->showError(title, message, terminalFlowFailure);
}

void MainWindow::hideInlineError()
{
    if (m_inlinePromptView != nullptr) {
        m_inlinePromptView->hideError();
    }
}

MainWindow::FlowState MainWindow::deriveFlowState() const
{
    // 单一派生源，按优先级从高到低：
    // 出票/候补成功横幅 > 等待起售 > 抢票中 > 终态失败横幅 > 在途查询 > 空闲。
    if (m_pendingOrder) {
        return m_pendingOrderCandidate ? FlowState::PendingCandidatePay
                                       : FlowState::PendingTicketPay;
    }
    if (m_grabPending) {
        return FlowState::WaitingSale;
    }
    if (m_grab != nullptr && m_grab->isActive()) {
        return FlowState::Grabbing;
    }
    if (m_flowFailure && m_inlinePromptView != nullptr
        && m_inlinePromptView->hasVisibleError()) {
        return FlowState::Failed;
    }
    if (m_querySession.roundActive()) {
        return FlowState::Querying;
    }
    return FlowState::Idle;
}

void MainWindow::refreshFlowState()
{
    if (m_statusPanel == nullptr) {
        return;
    }
    // 文案与色调在同一个 switch 里映射：改文案/翻译不会让配色静默失效。
    QString text;
    QString tone;
    switch (deriveFlowState()) {
    case FlowState::Idle:
        text = tr("空闲");
        tone = QString();
        break;
    case FlowState::Querying:
        text = tr("查询中");
        tone = QStringLiteral("busy");
        break;
    case FlowState::Grabbing:
        text = tr("抢票中");
        tone = QStringLiteral("busy");
        break;
    case FlowState::WaitingSale:
        text = tr("等待起售");
        tone = QStringLiteral("busy");
        break;
    case FlowState::PendingTicketPay:
        text = tr("出票待支付");
        tone = QStringLiteral("success");
        break;
    case FlowState::PendingCandidatePay:
        text = tr("候补待支付");
        tone = QStringLiteral("success");
        break;
    case FlowState::Failed:
        text = tr("抢票失败");
        tone = QStringLiteral("error");
        break;
    }
    m_statusPanel->setFlowState(text, tone);
}

QString MainWindow::currentAccount() const
{
    if (m_config == nullptr) {
        return QString();
    }
    // 扫码/短信登录路径没有 userName，只有账号输入时回落 account。
    const QString &user = m_config->loginInfo.userName;
    return !user.trimmed().isEmpty() ? user : m_config->loginInfo.account;
}

void MainWindow::refreshCdnStatus()
{
    if (m_statusPanel == nullptr) {
        return;
    }
    // 状态栏只展示事实：直连或启用的节点，不臆造代理启动结果。
    const bool enabled = m_configService.value(core::kCdnProxyEnabled, false).toBool();
    const QString selected = m_configService.value(core::kCdnProxySelectedIp, QString())
                                 .toString().trimmed();
    const QString info = enabled
        ? (selected.isEmpty() ? tr("CDN：已启用（未选节点）")
                              : tr("CDN：%1").arg(selected))
        : tr("CDN：直连");
    m_statusPanel->setCdnInfo(info);
}

void MainWindow::showTicketedBanner(const core::notify::TicketedNotice &notice)
{
    if (m_successBanner == nullptr || m_successBannerLabel == nullptr) {
        return;
    }
    m_lastTicketedKind = notice.kind;
    const bool candidate = notice.kind == core::notify::TicketedKind::Candidate;
    // 统一口径为"待支付"，避免横幅/状态栏/通知互相矛盾；只报事实，不臆造截止时间。
    QStringList parts;
    parts << (candidate ? tr("候补兑现成功（待支付），请于 20 分钟内完成支付")
                        : tr("出票成功（待支付），请尽快完成支付"));
    if (!notice.trainCode.isEmpty()) {
        parts << notice.trainCode;
    }
    if (!notice.travelDate.isEmpty()) {
        parts << notice.travelDate;
    }
    if (!notice.candidateDates.isEmpty()) {
        parts << tr("候选日期 %1").arg(notice.candidateDates.join(QStringLiteral("、")));
    }
    if (!notice.candidateTrains.isEmpty()) {
        parts << tr("候选车次 %1").arg(notice.candidateTrains.join(QStringLiteral("、")));
    }
    if (!notice.reserveNo.isEmpty()) {
        parts << tr("候补单号 %1").arg(notice.reserveNo);
    }
    const QString text = parts.join(tr(" · "));
    m_successBannerBaseText = text;
    m_successBannerLabel->setText(text);
    m_successBannerLabel->setAccessibleName(text);
    if (m_notificationHintLabel != nullptr) {
        m_notificationHintLabel->clear();
        if (m_noticeCenter != nullptr) {
            m_noticeCenter->setActive(m_notificationHintLabel, false);
        }
    }
    m_deliveryFailureTexts.clear();
    m_disabledChannelTexts.clear();
    m_pendingOrder = true;
    m_pendingOrderCandidate = candidate;
    updatePendingOrderUi();
    refreshFlowState();
}

void MainWindow::showPendingOrderBanner(const QString &message, bool candidate)
{
    if (m_successBanner == nullptr || m_successBannerLabel == nullptr) {
        return;
    }
    m_lastTicketedKind = candidate ? core::notify::TicketedKind::Candidate
                                   : core::notify::TicketedKind::Order;
    m_successBannerBaseText = message;
    m_successBannerLabel->setText(message);
    m_successBannerLabel->setAccessibleName(message);
    if (m_notificationHintLabel != nullptr) {
        m_notificationHintLabel->clear();
        if (m_noticeCenter != nullptr) {
            m_noticeCenter->setActive(m_notificationHintLabel, false);
        }
    }
    m_deliveryFailureTexts.clear();
    m_disabledChannelTexts.clear();
    m_pendingOrder = true;
    m_pendingOrderCandidate = candidate;
    updatePendingOrderUi();
    refreshFlowState();
}

void MainWindow::updatePendingOrderUi()
{
    if (m_noticeCenter != nullptr) {
        m_noticeCenter->setActive(m_successBanner, m_pendingOrder);
        m_noticeCenter->setActive(m_pendingOrderBar, false);
    }
    if (m_pendingOrderLabel != nullptr) {
        m_pendingOrderLabel->setText(tr("1 笔订单待支付 · %1")
            .arg(m_pendingOrderCandidate ? tr("候补订单") : tr("车票订单")));
    }
}

void MainWindow::clearPendingOrder()
{
    m_pendingOrder = false;
    m_pendingOrderCandidate = false;
    if (m_noticeCenter != nullptr) {
        m_noticeCenter->setActive(m_successBanner, false);
        m_noticeCenter->setActive(m_pendingOrderBar, false);
    }
    refreshFlowState();
}

void MainWindow::requestStopGrab()
{
    if (m_grab == nullptr || !m_grab->isActive()) {
        return;
    }
    // 提交中/候选中停止可能丢失已生成订单的结果，必须二次确认。
    if (isTicketFlowBusy()) {
        QMessageBox box(QMessageBox::Warning, tr("确认停止抢票"),
                        tr("订单正在提交/候选中，停止后不再接收结果，可能已生成待支付订单。\n"
                           "建议等待结果，或停止后到 12306 待支付订单核对。\n"
                           "确定仍要停止抢票吗？"),
                        QMessageBox::NoButton, this);
    // macOS 默认使用原生 NSAlert：不遵循 QSS，也不含 qt_msgbox_label/可点击按钮，
    // 统一走 Qt Widget 对话框，保证跨平台样式与外链、自动化交互一致。
    box.setOption(QMessageBox::Option::DontUseNativeDialog);
        QPushButton *stay = box.addButton(tr("等待结果"), QMessageBox::AcceptRole);
        QPushButton *quit = box.addButton(tr("停止抢票"), QMessageBox::DestructiveRole);
        stay->setObjectName(QStringLiteral("secondaryButton"));
        quit->setObjectName(QStringLiteral("dangerButton"));
        stay->setAutoDefault(false);
        quit->setAutoDefault(false);
        box.setDefaultButton(stay);
        box.exec();
        if (box.clickedButton() != quit) {
            return;
        }
        showAbortBanner();
    }
    m_grab->stopGrab();
}

void MainWindow::showAbortBanner()
{
    // 中止提醒有界显示（60s）并参与通知栈优先级，不再无限常驻。
    if (m_noticeCenter != nullptr) {
        m_noticeCenter->setTtl(m_abortBanner, 60 * 1000);
    }
    const QString hint = tr("提交已中止，可能已生成待支付订单，请到 12306 待支付订单核对");
    showToast({hint, core::FeedbackSeverity::Warning, false});
    statusBar()->showMessage(hint, 15000);
}

void MainWindow::invalidatePendingConfirmation()
{
    if (m_grab == nullptr || !m_grab->confirmationPending()) {
        return;
    }
    hideInlinePrompt();
    showToast({tr("查询条件或选择已变更，请重新确认后开始抢票"),
               core::FeedbackSeverity::Info, false});
}

void MainWindow::showFrozenTrainNotice(const QString &trainLabel, int seconds)
{
    // 冻结提示按剩余秒数刷新并在到期后自动收起，不再常驻误导用户。
    m_frozenNoticeExpiresAtMs = QDateTime::currentMSecsSinceEpoch() + qMax(0, seconds) * 1000LL;
    m_frozenNoticeShownSeconds = seconds;
    if (m_frozenBannerLabel != nullptr) {
        m_frozenBannerLabel->setText(tr("车次 %1 冻结中，剩余 %2 秒（可在「查看/解冻」中管理）")
                                         .arg(trainLabel).arg(seconds));
    }
    if (m_noticeCenter != nullptr) {
        m_noticeCenter->setActive(m_frozenBanner, true);
    }
}

void MainWindow::handleDeliveryResult(const QString &channel, bool success,
                                      const QString &message, bool ticketed)
{
    // 设置页的“测试发送”回执不进成功横幅；只有出票通知的真实投递失败才需要主窗口提示。
    if (!ticketed || success || m_notificationHintLabel == nullptr) {
        return;
    }
    const bool isWx = channel == QStringLiteral("微信");
    const bool isWebhook = channel == QStringLiteral("Webhook");
    const QString pageKey = isWx ? QStringLiteral("wxnotify")
                           : isWebhook ? QStringLiteral("webhook")
                                       : QStringLiteral("notify");
    const QString item = tr("%1通知发送失败：%2").arg(channel, message);
    if (!m_deliveryFailureTexts.contains(item)) {
        m_deliveryFailureTexts.append(item);
    }
    const QString hint = tr("%1（<a href=\"%2\">检查通知设置</a>）")
                             .arg(m_deliveryFailureTexts.join(QStringLiteral("；")), pageKey);
    m_notificationHintLabel->setText(hint);
    m_notificationHintLabel->setAccessibleName(
        tr("%1，检查通知设置").arg(m_deliveryFailureTexts.join(QStringLiteral("；"))));
    if (m_noticeCenter != nullptr) {
        m_noticeCenter->setTtl(m_notificationHintLabel, 30 * 1000);
    }
    // 结果与横幅可见性解耦，横幅收起时走 toast + 状态栏，不再静默丢弃。
    if (m_successBanner == nullptr || m_successBanner->isHidden()) {
        showToast({m_deliveryFailureTexts.join(QStringLiteral("；")),
                   core::FeedbackSeverity::Error, false});
        statusBar()->showMessage(m_deliveryFailureTexts.join(QStringLiteral("；")), 10000);
    }
}

void MainWindow::hideTicketedBanner()
{
    // 「收起提醒」只收起大横幅，待支付事实仍在并保留紧凑入口。
    if (m_noticeCenter != nullptr) {
        m_noticeCenter->setActive(m_successBanner, false);
        m_noticeCenter->setActive(m_pendingOrderBar, m_pendingOrder);
    }
    refreshFlowState();
}

void MainWindow::hideInlinePrompt()
{
    if (m_inlinePromptView != nullptr) {
        m_inlinePromptView->hide();
    }
}

void MainWindow::updateGrabBanner()
{
    if (m_grabBannerPresenter != nullptr) {
        m_grabBannerPresenter->refresh();
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // 抢票/等待起售期间关窗或 Ctrl+Q 必须先确认，默认留在抢票；
    // 点 X / Esc（clickedButton()==nullptr）视为留在当前状态，绝不当作同意退出。
    if (m_grab != nullptr && m_grab->isActive()) {
        const QString state = m_grab->isPending() ? tr("等待起售") : tr("正在抢票");
        const QString busyWarning = isTicketFlowBusy()
            ? tr("\n订单正在提交/候选中，退出后不再接收结果，可能已生成待支付订单，请到 12306 待支付订单核对。")
            : QString();
        QMessageBox box(QMessageBox::Warning, tr("确认退出"),
                        tr("当前%1。退出会停止抢票并丢弃排队任务。%2\n要继续抢票请点“继续抢票”，要退出请点“停止并退出”。")
                            .arg(state, busyWarning),
                        QMessageBox::NoButton, this);
    // macOS 默认使用原生 NSAlert：不遵循 QSS，也不含 qt_msgbox_label/可点击按钮，
    // 统一走 Qt Widget 对话框，保证跨平台样式与外链、自动化交互一致。
    box.setOption(QMessageBox::Option::DontUseNativeDialog);
        QPushButton *stay = box.addButton(tr("继续抢票"), QMessageBox::AcceptRole);
        QPushButton *quit = box.addButton(tr("停止并退出"), QMessageBox::DestructiveRole);
        // 主次/危险动作视觉分级；保留默认按钮为“继续抢票”。
        stay->setObjectName(QStringLiteral("secondaryButton"));
        quit->setObjectName(QStringLiteral("dangerButton"));
        stay->setAutoDefault(false);
        quit->setAutoDefault(false);
        box.setDefaultButton(stay);
        box.exec();
        if (box.clickedButton() != quit) {
            event->ignore();
            return;
        }
        m_grab->stopGrab();
    }
    // 待支付订单提醒独立确认：抢票退出确认过之后仍要单独问一次，
    // 不再共用同一个确认标志（失效场景：会直接跳过支付提醒）。
    if (m_pendingOrder) {
        QMessageBox box(QMessageBox::Warning, tr("待支付订单提醒"),
                        tr("仍有待支付订单，退出后客户端不再提醒，请在 20 分钟内到 12306 完成支付。\n"
                           "确定退出吗？"),
                        QMessageBox::NoButton, this);
    // macOS 默认使用原生 NSAlert：不遵循 QSS，也不含 qt_msgbox_label/可点击按钮，
    // 统一走 Qt Widget 对话框，保证跨平台样式与外链、自动化交互一致。
    box.setOption(QMessageBox::Option::DontUseNativeDialog);
        QPushButton *stay = box.addButton(tr("留在客户端"), QMessageBox::AcceptRole);
        QPushButton *quit = box.addButton(tr("仍要退出"), QMessageBox::DestructiveRole);
        stay->setObjectName(QStringLiteral("secondaryButton"));
        quit->setObjectName(QStringLiteral("dangerButton"));
        stay->setAutoDefault(false);
        quit->setAutoDefault(false);
        box.setDefaultButton(stay);
        box.exec();
        if (box.clickedButton() != quit) {
            event->ignore();
            return;
        }
    }
    // 窗口尺寸、分栏比例、日志折叠与列显示都记下来，下次启动直接回到原位。
    saveUiState();
    event->accept();
}

void MainWindow::updateNetQualityStatus(int ms)
{
    m_statusPanel->setNetQuality(ms);
    if (ms != -1) {
        updateLatencyChart(ms);
    }
}

void MainWindow::restoreQueryConditionUi()
{
    m_query->restoreFromConfig();
}

void MainWindow::showStatusBarMessage(const QString &message)
{
    // 状态栏面板在构造函数里创建；这里再挡一道，避免调用顺序变化时解引用空指针。
    if (!m_statusPanel) {
        return;
    }
    m_statusPanel->showMessage(message);
}

core::SelectionContext MainWindow::buildSelectionContext()
{
    core::SelectionContext ctx;
    ctx.seatTypes = m_selection->selection()->seatTypes();
    ctx.selectedTrainSet = m_selection->selection()->trainSet();
    ctx.selectedTrainList = m_selection->selection()->trainList();
    ctx.passengerItems = m_selection->selection()->passengerItems();
    ctx.passengers = m_selection->selection()->passengers();
    // allPassengers 不在这里填：完整乘车人资料（证件号等）是网络线程独占的权威，
    // 由 QueryTicket 在回包分析前从 sessionData 取快照填入。界面只传"选了谁"的
    // 结构化身份，展示串仅供摘要使用，算法不拿它反查人。
    ctx.grabSetting = (*m_config).grabSetting;
    ctx.candidateSetting = (*m_config).candidateSetting;
    // 收敛：下单/候补/补查命令所需的界面选择在这里按值冻结，随查询进网络线程。
    // 网络线程分析后直接用它们组装命令，不再回 GUI 读选座快照与车次号映射。
    const SelectionSnapshot snap = m_selection->selection()->snapshot();
    ctx.seatChoices = snap.seatChoices;
    ctx.trainNoMap = snap.trainNoMap;
    // 冻结车次不在这里填：它是网络线程独占的权威状态，由 QueryTicket 在
    // 回包分析前从 FrozenTrain 取一份值快照填入 SelectionContext。
    // 快照里没有回调：分析只产出事实，发现的候补席别由 QueryTicket 在
    // buildFlowCommands() 里统一打包给订单流，日志措辞由
    // app::analysisMessages 翻译。
    return ctx;
}

void MainWindow::formatOutput(const QString &output)
{
    m_logDock->appendLog(output);
}

void MainWindow::formatWithColorOutput(const QString &output, const QColor color)
{
    m_logDock->appendColorLog(output, color);
}

void MainWindow::about()
{
    // 关于对话框：项目简介、免责声明、开源许可证与仓库地址，外链支持鼠标与键盘打开。
    const QString text = tr(
        "<p>云映 12306 桌面客户端，基于 Qt 6 与 C++17 构建，"
        "提供查票、选座、抢票、候补与支付等行程协助能力。</p>"
        "<p>本项目非 12306 官方客户端，仅供学习与技术交流；"
        "请遵守 12306 服务条款及相关法律法规，规范使用。</p>"
        "<p>开源许可证：GNU General Public License v3.0（GPL-3.0），"
        "详见 <a href=\"https://www.gnu.org/licenses/gpl-3.0.html\">许可证全文</a>。</p>"
        "<p>项目地址：<a href=\"https://github.com/zezeez/12306-yunying/\">"
        "https://github.com/zezeez/12306-yunying/</a></p>");
    QMessageBox box(QMessageBox::Information, tr("关于云映 12306 客户端"), text, QMessageBox::Ok, this);
    // macOS 默认使用原生 NSAlert：不遵循 QSS，也不含 qt_msgbox_label/可点击按钮，
    // 统一走 Qt Widget 对话框，保证跨平台样式与外链、自动化交互一致。
    box.setOption(QMessageBox::Option::DontUseNativeDialog);
    if (QLabel *label = box.findChild<QLabel *>(QStringLiteral("qt_msgbox_label"))) {
        label->setOpenExternalLinks(true);
        label->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    }
    box.exec();
}

void MainWindow::onlineHelp()
{
    QDesktopServices::openUrl(QUrl(_("https://op9.top/help.html#quick-start")));
}

void MainWindow::setAnonymousQueryBootstrapApplier(std::function<void()> applier)
{
    m_anonymousQueryBootstrapApplier = std::move(applier);
}

void MainWindow::setCdnConfigApplier(std::function<void(bool, int, QString,
    std::function<void(net::CdnApplyResult)>)> applier)
{
    if (m_cdnController != nullptr) {
        m_cdnController->setConfigApplier(std::move(applier));
    }
}

void MainWindow::setCdnTester(
    std::function<void(QString, std::function<void(QStringList, QStringList)>)> tester)
{
    if (m_cdnController != nullptr) {
        m_cdnController->setTester(std::move(tester));
    }
}

void MainWindow::setCdnTestCanceller(std::function<void()> canceller)
{
    if (m_cdnController != nullptr) {
        m_cdnController->setTestCanceller(std::move(canceller));
    }
}

void MainWindow::setCdnDnsResolver(
    std::function<void(const net::CdnDnsQuery &, std::function<void(QStringList)>)> resolver)
{
    if (m_cdnController != nullptr) {
        m_cdnController->setDnsResolver(std::move(resolver));
    }
}

void MainWindow::setCdnDnsCanceller(std::function<void()> canceller)
{
    if (m_cdnController != nullptr) {
        m_cdnController->setDnsCanceller(std::move(canceller));
    }
}

void MainWindow::setCdnIpLocationResolver(
    std::function<void(const QStringList &,
                       std::function<void(const QMap<QString, QString> &)>)> resolver)
{
    if (m_cdnController != nullptr) {
        m_cdnController->setIpLocationResolver(std::move(resolver));
    }
}

void MainWindow::setCdnIpLocationCanceller(std::function<void()> canceller)
{
    if (m_cdnController != nullptr) {
        m_cdnController->setIpLocationCanceller(std::move(canceller));
    }
}

void MainWindow::requestCdnNodeLocations()
{
    if (settingDialog != nullptr) {
        settingDialog->requestCdnNodeLocations();
    }
}

MainWindow::~MainWindow()
{
    // 在窗口仍存活时先清掉网络侧在途探测回调。转发给控制器（它是本窗口
    // 子对象，先于 delete stack 析构）；控制器析构里也会再调一次，幂等。
    if (m_cdnController != nullptr) {
        m_cdnController->cancelTest();
        m_cdnController->cancelDns();
    }
}
