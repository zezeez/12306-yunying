#include "app/shell/mainwindow.h"
#include "app/charts/barchart.h"
#include "app/charts/linechart.h"
#include "app/views/dialogs/settingdialog.h"
#include "app/views/dialogs/selltimequerydialog.h"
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
#include "app/presentation/grabcontroller.h"
#include "app/presentation/musiccontroller.h"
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
#include "ui_mainwindow.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "app/views/widgets/completeredit.h"
#include "app/shell/appcontroller.h"
#include "app/services/notificationservice.h"
#include "net/transport/networkexecutor.h"
#include "net/common/netmetrics.h"
#include "core/log/log_bus.h"
#include "net/contracts/isupportservice.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iorderflowservice.h"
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
#include <QTableView>
#include <QTableWidget>
#include <QPushButton>
#include <QDockWidget>
#include <QHeaderView>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonArray>
#include <QJsonObject>
#include <QCloseEvent>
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
#include <QMenu>
#include <QAction>
#include "app/views/delegates/icondelegate.h"
#include "app/views/widgets/logdock.h"
#include "app/views/widgets/statusbarpanel.h"
#include "version.h"

using namespace Qt;


MainWindow::MainWindow(net::NetworkExecutor *executor, NetMetrics *metrics, core::LogBus *logBus,
                       ISupportService *support, ILoginService *login, IPayService *pay,
                       IQueryService *query, IOrderFlowService *orderFlow, ConfigData *config,
                       core::ConfigService &configService, QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_executor(executor)
    , m_metrics(metrics)
    , m_logBus(logBus)
    , m_supportService(support)
    , m_loginService(login)
    , m_payService(pay)
    , m_queryService(query)
    , m_orderFlow(orderFlow)
    , m_config(config)
    , m_configService(configService)
{
    ui->setupUi(this);

    // 所有 flow 的渲染出口：登录页与各类对话框只在这里构造。
    m_flowView = new app::FlowView(executor, login, config, configService, this, this);

    QWidget *widget = new QWidget(this);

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
    connect(m_query, &app::QueryPanel::showTypeToggled, this, &MainWindow::switchTicketShowType);
    connect(m_query, &app::QueryPanel::selectionChanged, this, [this]() {
        // H4：换站/换日期由选择服务显式清空右侧选择、车次映射与可选集合，
        // 并广播 selectionChanged；对话框按快照重绘，不再依赖列表计数信号。
        if (m_selection != nullptr) {
            m_selection->clearForQueryChange();
        }
        if (m_presenter != nullptr) {
            m_presenter->setRequeryMidStation(true);
        }
    });

    // 这两个按钮不属于查询条件，等抓票控制器拆出来再随它迁移。
    m_query->appendWidget(playMusicPb = new QPushButton);
    playMusicPb->setText(tr("试听音乐"));
    m_query->appendWidget(grabTicketPb = new QPushButton);
    grabTicketPb->setText(tr("开始"));
    QVBoxLayout *vLayout = new QVBoxLayout;
    vLayout->addWidget(m_query->widget());
    // 表格视图、模型、代理与右键菜单都归 TrainTableController，主窗口只摆放视图。
    m_selection = new SelectionPanel(m_executor, m_queryService, m_orderFlow, m_config, m_configService, this, this);
    m_table = new app::TrainTableController(m_selection, m_config, m_logBus, this);
    m_table->setShowTypesProvider([this]() {
        return settingDialog != nullptr ? settingDialog->visibleTrainTypes() : QVector<bool>();
    });
    m_table->setGrabActiveChecker([this]() { return m_grab != nullptr && m_grab->isActive(); });
    m_table->setShowPriceProvider([this]() { return m_showTicketPrice; });
    m_stopStations = new app::StopStationFlow(m_executor, m_queryService, m_config, this);
    m_stopStations->setSelectionReader([this]() { return m_table->selectedStopStationArgs(); });
    connect(m_table, &app::TrainTableController::stopStationRequested,
            m_stopStations, &app::StopStationFlow::querySelected);
    connect(m_stopStations, &app::StopStationFlow::stopStationResultReady,
            m_flowView, &app::FlowView::showStopStationTable);
    QHBoxLayout *hLayout2 = new QHBoxLayout;
    hLayout2->setSpacing(10);
    hLayout2->addWidget(m_table->viewHost());
    vLayout->addLayout(hLayout2);

    // 查询结果分派器：解析/分析/提交草稿都在这里，窗口只接收“该渲染什么”。
    m_presenter = new app::QueryPresenter(m_executor, m_queryService, m_orderFlow, m_config,
                                         m_selection->selection(), m_logBus, this);
    // 停止请求只表达「该停了」：调幂等的 stopGrab()，不走 toggle()。
    // toggle() 是界面入口，会按当前状态决定启动还是停止——用它来表达
    // 「停止」就等于把意图交给接收方去猜。
    m_presenter->setGrabStopRequest([this]() { if (m_grab != nullptr) { m_grab->stopGrab(); } });
    m_presenter->setTrainAutoAddFilter([this](const QString &startTime) { return m_table->canAddNewTrain(startTime); });
    // 控件读写留在 SelectionPanel：presenter 只拿到这四个窄回调。
    m_presenter->setTrainExistsChecker([this](const core::TrainIdentifyKey &key) { return m_selection->hasTrain(key); });
    m_presenter->setTrainAutoAdder([this](const core::TrainChoice &choice) {
        m_selection->autoAddTrain(choice);
    });
    m_presenter->setSeatChoiceReader([this](QChar seatType) { return m_selection->seatChoice(seatType); });
    m_presenter->setTrainNoMapReader([this]() { return m_selection->trainNoMap(); });
    connect(m_presenter, &app::QueryPresenter::clearRowsRequested, this, [this]() {
        m_table->clearRows();
    });
    connect(m_presenter, &app::QueryPresenter::rowsReady, this,
            [this](const core::TicketQueryResult &queryResult) {
                // 让出一次事件循环：先更新查询计数，再渲染整张表。
                QTimer::singleShot(0, m_table,
                                   [this, queryResult]() { m_table->present(queryResult); });
            });
    selltimeDialog = new SellTimeQueryDialog(m_executor, m_queryService, m_config, this);
    selltimeDialog->setStationCodeResolver([this](const QString &name) {
        return m_stationDir.codeByName.value(name);
    });

    statChart = new BarChartView(this);
    delayChart = new LineChartView(this);
    delayChart->setTitle(_("时延统计"));
    delayChart->setXSeriesTitle(_("过去/小时"));
    delayChart->setYSeriesTitle(_("ms"));

    notifyMng = new NotifyManager(this);
    notifyMng->setCloseMode(ECLOSEMANUAL);

    m_presenter->setRequeryMidStation(true);

    m_upgrade = new UpgradeManager(m_executor, m_supportService, m_logBus, this);
    m_update = new app::UpdateFlow(m_upgrade, this);
    connect(m_update, &app::UpdateFlow::confirmationRequested,
            m_flowView, &app::FlowView::showConfirmation);
    connect(m_update, &app::UpdateFlow::errorOccurred,
            m_flowView, &app::FlowView::showError);
    // 登录态与登录页切换：网络信号与状态迁移在 flow 里，控件在 FlowView 里。
    m_session = new app::SessionFlow(m_executor, m_loginService, this);
    m_session->setGrabActiveChecker([this]() { return m_grab != nullptr && m_grab->isActive(); });
    connect(m_session, &app::SessionFlow::loginStateChanged, this, [this](bool isLogin) {
        m_statusPanel->setLoginState(isLogin);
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
    m_statusPanel = new StatusBarPanel(statusBar(), this);
    connect(m_statusPanel, &StatusBarPanel::loginRequested, m_session, &app::SessionFlow::showLogin);
    connect(m_statusPanel, &StatusBarPanel::logoutRequested, m_session, &app::SessionFlow::logout);

    createDockWidget();

    m_music = new app::MusicController(m_config, this);
    connect(m_music, &app::MusicController::playingChanged, this, [this](bool playing) {
        playMusicPb->setText(playing ? tr("停止音乐") : tr("试听音乐"));
    });
    connect(playMusicPb, &QPushButton::clicked, m_music, &app::MusicController::toggle);

    // 抢票状态机与界面解耦：控制器只发信号，按钮文案/面板禁用/进度条都在这里接线。
    m_grab = new app::GrabController(m_executor, m_loginService, m_orderFlow, m_config,
                                     m_selection->selection(), m_logBus, this);
    m_grab->setShowPriceProvider([this]() { return m_showTicketPrice; });
    connect(grabTicketPb, &QPushButton::clicked, m_grab, &app::GrabController::toggle);
    connect(m_grab, &app::GrabController::confirmationRequested,
            m_flowView, &app::FlowView::showConfirmation);
    // 启动前的登录探测失败：明确告知用户，并把登录页摆出来，而不是静默停住。
    connect(m_grab, &app::GrabController::loginRequired, this, [this]() {
        m_flowView->showError(tr("抢票未启动"), tr("登录态已失效，请先登录后再开始抢票。"));
        m_session->showLogin();
    });
    connect(m_grab, &app::GrabController::grabStateChanged, this, [this](bool active) {
        grabTicketPb->setText(active ? tr("停止") : tr("开始"));
        m_query->setFlowBusy(active);
        m_table->setFlowActive(active);
        if (active) {
            m_selection->passengerDialog()->enterGrabTicketMode();
            m_selection->seatTypeDialog()->enterGrabTicketMode();
            m_selection->trainNoDialog()->enterGrabTicketMode();
        } else {
            m_selection->passengerDialog()->exitGrabTicketMode();
            m_selection->seatTypeDialog()->exitGrabTicketMode();
            m_selection->trainNoDialog()->exitGrabTicketMode();
        }
    });
    connect(m_grab, &app::GrabController::pendingStateChanged, this, [this](bool pending) {
        grabTicketPb->setText(pending ? tr("停止") : tr("开始"));
    });
    connect(m_grab, &app::GrabController::queryDue, this, &MainWindow::queryTicket);
    connect(m_grab, &app::GrabController::switchPriceDisplayRequested, this, [this]() {
        switchTicketShowType();
    });
    connect(m_grab, &app::GrabController::progressMaximumChanged,
            m_statusPanel, &StatusBarPanel::setProgressMaximum);
    connect(m_grab, &app::GrabController::progressResetRequested,
            m_statusPanel, &StatusBarPanel::resetProgress);
    connect(m_grab, &app::GrabController::progressStepRequested,
            m_statusPanel, &StatusBarPanel::advanceProgress);

    // 通知投递不挂在对话框上；AppController 把网络事实翻译成上述幂等动作。
    m_notifications = new app::NotificationService(
        m_executor, m_supportService, m_config, m_logBus, this);
    connect(m_supportService, &ISupportService::wxNotifyReplyReceived,
            m_notifications, &app::NotificationService::onWxNotifyReply, Qt::QueuedConnection);
    connect(m_supportService, &ISupportService::wxNotifyStatusReceived,
            m_notifications, &app::NotificationService::onWxNotifyStatus, Qt::QueuedConnection);
    m_appController = new app::AppController(
        m_loginService, m_queryService, m_orderFlow, m_supportService,
        m_grab, m_music, m_notifications, m_config, this);

    widget->setLayout(vLayout);
    setCentralWidget(widget);

    createUiComponent();

    restoreQueryConditionUi();

    statusBar()->showMessage(QStringLiteral("准备就绪"));
    resize(QSize(1200, 800));
    connectServiceEvents();
    connectDialogSignals();
}

void MainWindow::connectDialogSignals()
{
    // 选择区内部的互相联动（tips 标签、座位人数、推乘客名单）已移进 SelectionPanel。

    // 对时是应用级动作：设置页只发信号，由主窗口执行。
    connect(settingDialog, &SettingDialog::timeSyncRequested, this, &MainWindow::syncTime);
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
        QVector<int> copy = values;
        statChart->update(copy);
    }, Qt::QueuedConnection);
    connect(m_metrics, &NetMetrics::delayUpdated,
            delayChart, &LineChartView::update, Qt::QueuedConnection);
    connect(m_metrics, &NetMetrics::networkQualityUpdated,
            this, &MainWindow::updateNetQualityStatus, Qt::QueuedConnection);
    connect(m_queryService, &IQueryService::infoMessage, this, [this](const QString &message) {
        QMessageBox::information(this, tr("温馨提示"), message, QMessageBox::Ok);
    }, Qt::QueuedConnection);
    connect(m_supportService, &ISupportService::stationNamesReceived, this,
            [this](const StationDirectory &directory) {
                if (!hasStationNameCompleter()) {
                    setStationNameCompleter(directory);
                }
            },
            Qt::QueuedConnection);
    // 分析已在回包线程完成；界面拿到的就是完整结果，不再为拿分析另发通知。
    connect(m_queryService, &IQueryService::ticketAnalysisReady, m_presenter,
            &app::QueryPresenter::onTicketAnalysisReady, Qt::QueuedConnection);
    connect(m_queryService, &IQueryService::stopStationResultReceived,
            m_stopStations, &app::StopStationFlow::show, Qt::QueuedConnection);
    connect(m_queryService, &IQueryService::frozenTrainChanged, this,
            [this](const core::TrainIdentifyKey &trainKey, bool frozen) {
                if (frozen) {
                    m_frozenTrains.insert(trainKey);
                } else {
                    m_frozenTrains.remove(trainKey);
                }
            }, Qt::QueuedConnection);
    connect(m_queryService, &IQueryService::passengersSnapshotReady, this,
            [this](const QVector<PassengerInfo> &passengers) { m_passengers = passengers; },
            Qt::QueuedConnection);
    connect(m_queryService, &IQueryService::passengerListsUpdated, this,
            [this](const QStringList &selected, const QStringList &unselected) {
        m_selection->passengerDialog()->clearPassenger();
        for (const QString &passenger : selected) {
            m_selection->passengerDialog()->addSelectedPassenger(passenger);
        }
        for (const QString &passenger : unselected) {
            m_selection->passengerDialog()->addUnSelectedPassenger(passenger);
        }
    }, Qt::QueuedConnection);
    connect(m_payService, &IPayService::paymentPageReady, this, [this](const QUrl &url) {
        if (QDesktopServices::openUrl(url)) {
            formatOutput(_("已在浏览器中打开支付页面，请在浏览器中完成支付"));
        } else {
            formatOutput(_("打开支付页面失败，请前往12306网站或12306手机APP完成支付"));
        }
    }, Qt::QueuedConnection);
    connect(m_supportService, &ISupportService::midStationNotificationReady,
            notifyMng, &NotifyManager::notify, Qt::QueuedConnection);
    connect(m_supportService, &ISupportService::updateInfoReceived,
            m_update, &app::UpdateFlow::showUpdateInfo, Qt::QueuedConnection);
    connect(m_appController, &app::AppController::closeCandidateViewRequested,
            settingDialog, &SettingDialog::closeCandidate, Qt::QueuedConnection);
}

void MainWindow::updateLatencyChart(int d)
{
    m_logDock->updateLatency(d);
}

void MainWindow::createDockWidget()
{
    QWidget *widget = new QWidget;
    QDockWidget *dock = new QDockWidget;
    dock->setFeatures(QDockWidget::DockWidgetMovable);
    dock->setFeatures(QDockWidget::DockWidgetClosable);

    addDockWidget(Qt::BottomDockWidgetArea, dock);
    dock->resize(dock->sizeHint());

    m_logDock = new LogDock;
    m_logDock->setFlowBusyChecker([this]() { return isTicketFlowBusy(); });

    QHBoxLayout *layout = new QHBoxLayout;

    QVBoxLayout *rightLayout = new QVBoxLayout;
    QPushButton *pb = new QPushButton(tr("起售查询"));
    connect(pb, &QPushButton::clicked, selltimeDialog, &SellTimeQueryDialog::show);
    rightLayout->addWidget(pb);
    rightLayout->addWidget(m_statusPanel->loginButton());

    settingDialog = new SettingDialog(m_notifications, m_config, m_configService, this);
    settingDialog->setUp();
    pb = new QPushButton(tr("设置"));
    connect(pb, &QPushButton::clicked, settingDialog, &SettingDialog::show);
    rightLayout->addWidget(pb);

    layout->addWidget(m_selection->widget());
    layout->addWidget(m_logDock);
    layout->addLayout(rightLayout);
    widget->setLayout(layout);
    dock->setWidget(widget);
}

void MainWindow::createUiComponent()
{
    QAction *action;
    QMenu *menu;

    menu = menuBar()->addMenu(tr("&文件"));

    /*
    action = new QAction(tr("&注销..."), this);
    action->setStatusTip(tr("注销登陆"));
    connect(action, &QAction::triggered, this, &MainWindow::logout);
    menu->addAction(action);
    */

    action = new QAction(tr("&退出..."), this);
    action->setShortcut(tr("Ctrl+Q"));
    action->setStatusTip(tr("退出程序"));
    connect(action, &QAction::triggered, this, &MainWindow::close);
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&操作"));

    action = new QAction(tr("&立即同步时间"), this);
    action->setStatusTip(tr("立即从指定的时间服务器同步时间"));
    connect(action, &QAction::triggered, this, &MainWindow::manualSyncTime);
    menu->addAction(action);

    action = new QAction(tr("&支付未支付的订单"), this);
    action->setStatusTip(tr("支付未支付的订单"));
    connect(action, &QAction::triggered, m_payService,
            [pay = m_payService]() { pay->queryNoCompleteOrder(); });
    menu->addAction(action);

    action = new QAction(tr("&支付未支付的候补订单"), this);
    action->setStatusTip(tr("支付未支付的候补订单"));
    connect(action, &QAction::triggered, m_payService,
            [pay = m_payService]() { pay->cqueryQueue(); });
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&显示"));

    action = new QAction(tr("&历史提交..."), this);
    action->setStatusTip(tr("查看历史提交记录"));
    connect(action, &QAction::triggered, m_logDock, &LogDock::showHistoryDialog);
    menu->addAction(action);

    action = new QAction(tr("&设置..."), this);
    action->setStatusTip(tr("打开设置界面"));
    connect(action, &QAction::triggered, settingDialog, &SettingDialog::show);
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&统计"));

    action = new QAction(tr("异常..."), this);
    action->setStatusTip(tr("显示异常统计图"));
    connect(action, &QAction::triggered, statChart, &BarChartView::show);
    menu->addAction(action);

    action = new QAction(tr("时延..."), this);
    action->setStatusTip(tr("显示时延统计图"));
    connect(action, &QAction::triggered, delayChart, &LineChartView::show);
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&帮助"));

    action = new QAction(tr("在线帮助..."), this);
    action->setStatusTip(tr("跳转到在线页面查看帮助"));
    connect(action, &QAction::triggered, this, &MainWindow::onlineHelp);
    menu->addAction(action);
    action = new QAction(tr("关于..."), this);
    action->setStatusTip(tr("显示版本信息"));
    connect(action, &QAction::triggered, this, &MainWindow::about);
    menu->addAction(action);
    action = new QAction(tr("关于Qt..."), this);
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

void MainWindow::queryTicket()
{
    const UserConfig &uc = (*m_config).getUserConfig();

    if (uc.staFromCode.isEmpty()) {
        formatOutput(_("请先填写出发站！"));
        return;
    }
    if (uc.staToName.isEmpty()) {
        formatOutput(_("请先填写到达站！"));
        return;
    }

    if (!uc.staFromCode.isEmpty() && !uc.staToCode.isEmpty()) {
        if (!isTicketFlowBusy()) {
            // 发起查询时就把这一轮要用的选择/配置冻结成值：回包线程直接用它分析，
            // 不会在半路回读界面控件，也不需要 GUI 事后再通知一次。
            core::analysis::AnalysisRequest input;
            const quint64 generation = ++m_queryGeneration;
            input.generation = generation;
            input.date = uc.tourDate;
            input.seatTypes = m_selection->selection()->seatTypes();
            input.trains = m_selection->selection()->trainSet();
            input.candidateSnapshot.context = buildSelectionContext();
            input.ticketSnapshot.context = input.candidateSnapshot.context;

            const bool grabbing = (m_grab != nullptr && m_grab->isActive());
            const bool candidateEnabled = grabbing && (*m_config).candidateSetting.isCandidate;
            const bool onlyCandidate = candidateEnabled && (*m_config).candidateSetting.onlyCandidate;
            input.grabMode = grabbing;
            input.wantTicket = grabbing && !onlyCandidate;
            input.wantCandidate = candidateEnabled;
            input.candidateFirst = candidateEnabled && (*m_config).candidateSetting.prioCandidate;
            input.onlyCandidate = onlyCandidate;

            // 界面先记下这一代；更早发出的回包即使晚到也不会触发动作。
            m_presenter->setAnalysisGeneration(generation);
            m_executor->post([query = m_queryService, input]() { query->queryTicket(input); });
        }
    } else {
        formatOutput(_("出发站或到达站的站点识别码为空！"));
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





void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    /*int ret = QMessageBox::warning(this,
                                   tr("提示"),
                                   tr("退出程序吗？"),
                                   QMessageBox::Yes | QMessageBox::No);

    if (ret == QMessageBox::Yes) {
        writeSettings();
        event->accept();
    } else {
        event->ignore();
    }*/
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
    ctx.passengers = m_selection->selection()->passengers();

    ctx.allPassengers = m_passengers;
    ctx.grabSetting = (*m_config).grabSetting;
    ctx.candidateSetting = (*m_config).candidateSetting;
    // 冻结车次按值拷进快照；分析期间冻结表再变化也不影响本轮结果。
    ctx.frozenTrains = m_frozenTrains;
    // 快照里没有回调：分析只产出事实，发现的候补席别由 QueryPresenter
    // 在 analyzeCandidate() 返回后统一投递给 orderFlow，日志措辞由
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
    QMessageBox::about(this, tr("关于云映"),
                       tr("<p>云映客户端版本 " THISVERSION "</p>"
                          "<p>本程序<a href=\"https://www.op9.top\">云映</a>仅限于个人使用，不可用于商业用途</p>"
                          "<p>本软件完全由个人靠业余时间开发，作者承诺软件不会上传或存储任何个人隐私信息，并且作者不会通过软件非法获利，请放心使用.</p>"
                          "<p>获取帮助&&问题反馈请发送邮件至gethelp@88.com</p>"
                          ));
}

void MainWindow::onlineHelp()
{
    QDesktopServices::openUrl(QUrl(_("https://op9.top/help.html#quick-start")));
}

MainWindow::~MainWindow()
{
    delete ui;
}
