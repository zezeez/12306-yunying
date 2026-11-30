#include "app/ui/mainwindow.h"
#include "app/ui/selectionmodel.h"
#include "app/ui/widget/querypanel.h"
#include "app/ui/widget/querypresenter.h"
#include "app/ui/widget/selectionpanel.h"
#include "app/ui/widget/traintablecontroller.h"
#include "app/ui/widget/updateflow.h"
#include "app/ui/widget/stopstationflow.h"
#include "app/ui/widget/sessionflow.h"
#include "app/ui/widget/grabcontroller.h"
#include "app/ui/widget/musiccontroller.h"
#include "app/ui/dialog/passengerdialog.h"
#include "app/ui/dialog/trainnodialog.h"
#include "app/ui/dialog/seattypedialog.h"
#include "app/ui/dialog/seatdialog.h"
#include "core/data/config_keys.h"
#include "core/data/config_store.h"
#include "app/ui/sysutil.h"
#include "core/domain/literals.h"
#include "core/domain/submit_draft.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_description.h"
#include "ui_mainwindow.h"
#include "core/data/appdata.h"
#include "app/ui/widget/completeedit.h"
#include "net/nethelper.h"
#include "net/payclient.h"
#include "net/query/queryticket.h"
#include "net/netevents.h"
#include "net/loginclient.h"
#include "net/supportclient.h"
#include "net/orderflow/orderflowimpl.h"
#include "app/ui/dialog/logindialog.h"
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
#include "core/analysis/analysis.h"
#include <QTableWidget>
#include <QCheckBox>
#include <QGroupBox>
#include <QListWidget>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QDesktopServices>
#include "app/ui/widget/buttondelegate.h"
#include "app/ui/widget/traintablewidget.h"
#include "core/analysis/train_row.h"
#include <QTimer>
#include <QStandardItemModel>
#include <QMenu>
#include <QAction>
#include "app/ui/widget/icondelegate.h"
#include "app/ui/widget/logdock.h"
#include "app/ui/widget/statusbarpanel.h"
#include "version.h"
#include "12306.h"

using namespace Qt;


MainWindow::MainWindow(NetHelper *nh, QWidget *parent) :
    QMainWindow(parent),
    ui(new Ui::MainWindow),
    m_net(nh),
    m_config(&AppConfig::instance().data())
{
    ui->setupUi(this);

    QWidget *widget = new QWidget(this);

    ntp.setLogBus(m_net->logBus());
    connect(&ntp, &Ntp::timeToSet, this, [this](const QDateTime &correctTime) {
        SysUtil::setSysTime(correctTime, m_net->logBus());
    });

    // 查询条件行自建控件；条件变化只在面板内部判定，主窗口只负责清空已选车次。
    m_query = new app::QueryPanel(m_config, &m_stationDir, this);
    connect(m_query, &app::QueryPanel::queryRequested, this, &MainWindow::queryTicket);
    connect(m_query, &app::QueryPanel::logMessage, this, &MainWindow::formatOutput);
    connect(m_query, &app::QueryPanel::showTypeToggled, this, &MainWindow::switchTicketShowType);
    connect(m_query, &app::QueryPanel::selectionChanged, this, [this]() {
        m_selection->trainNoDialog()->clearUnSelectedTrain();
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
    m_selection = new SelectionPanel(m_net, this, this);
    m_table = new app::TrainTableController(m_selection, m_config, this);
    m_stopStations = new app::StopStationFlow(m_net, m_config, m_table, this, this);
    connect(m_table, &app::TrainTableController::stopStationRequested,
            m_stopStations, &app::StopStationFlow::querySelected);
    QHBoxLayout *hLayout2 = new QHBoxLayout;
    hLayout2->setSpacing(10);
    hLayout2->addWidget(m_table->view());
    vLayout->addLayout(hLayout2);

    // 查询结果分派器：解析/分析/提交草稿都在这里，窗口只接收“该渲染什么”。
    m_presenter = new app::QueryPresenter(m_net, m_config, m_selection->selection(),
                                          m_selection->trainNoDialog(), m_selection->seatDialog(), this);
    m_presenter->setGrabStateChecker([this]() { return m_grab != nullptr && m_grab->isGrabbing(); });
    m_presenter->setGrabStopRequest([this]() { if (m_grab != nullptr) { m_grab->toggle(); } });
    m_presenter->setContextBuilder([this]() { return buildSelectionContext(); });
    m_presenter->setTrainAutoAddFilter([this](const QString &startTime) { return m_table->canAddNewTrain(startTime); });
    connect(m_presenter, &app::QueryPresenter::logMessage, this, &MainWindow::formatOutput);
    connect(m_presenter, &app::QueryPresenter::clearRowsRequested, this, [this]() {
        m_table->clearRows();
    });
    connect(m_presenter, &app::QueryPresenter::rowsReady, this,
            [this](const QVector<QStringList> &allTrain, const QVariantMap &stationMap) {
                QTimer::singleShot(0, this, [this, allTrain, stationMap]() {
                    updateTableView(allTrain, stationMap);
                });
            });
    selltimeDialog = new SellTimeQueryDialog(m_net, this);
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

    m_update = new app::UpdateFlow(m_net, this, this);
    // 登录态与登录页切换：网络信号、二维码/账密页、登录/注销后的界面切换都在这里。
    m_session = new app::SessionFlow(m_net, this, this);
    m_session->setGrabActiveChecker([this]() { return m_grab != nullptr && m_grab->isGrabbing(); });
    connect(m_session, &app::SessionFlow::loginStateChanged, this, [this](bool isLogin) {
        m_statusPanel->setLoginState(isLogin);
    });
    connect(m_session, &app::SessionFlow::statusMessage, this, [this](const QString &message) {
        statusBar()->showMessage(message);
    });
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
    m_grab = new app::GrabController(m_net, m_config, m_selection->selection(), settingDialog, this, this);
    connect(grabTicketPb, &QPushButton::clicked, m_grab, &app::GrabController::toggle);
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
    connect(m_grab, &app::GrabController::logMessage, this, &MainWindow::formatOutput);
    connect(m_grab, &app::GrabController::switchPriceDisplayRequested, this, [this]() {
        switchTicketShowType();
    });
    connect(m_grab, &app::GrabController::progressMaximumChanged,
            m_statusPanel, &StatusBarPanel::setProgressMaximum);
    connect(m_grab, &app::GrabController::progressResetRequested,
            m_statusPanel, &StatusBarPanel::resetProgress);
    connect(m_grab, &app::GrabController::progressStepRequested,
            m_statusPanel, &StatusBarPanel::advanceProgress);

    widget->setLayout(vLayout);
    setCentralWidget(widget);

    createUiComponent();

    restoreQueryConditionUi();

    statusBar()->showMessage(QStringLiteral("准备就绪"));
    resize(QSize(1200, 800));
    connectNetHelperEvents();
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

void MainWindow::connectNetHelperEvents()
{
    NetHelper *network = m_net;
    // 各组件自己的网络信号各自接线，主窗口只保留跨组件编排所需的连接。
    m_logDock->wireLogBus(network->logBus());
    selltimeDialog->wireNetEvents();
    settingDialog->wireNetEvents();
    connect(network->events(), &NetEvents::statisticsUpdated, this, [this](const QVector<int> &values) {
        QVector<int> copy = values;
        statChart->update(copy);
    }, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::delayUpdated,
            delayChart, &LineChartView::update, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::networkQualityUpdated,
            this, &MainWindow::updateNetQualityStatus, Qt::QueuedConnection);
#ifdef HAS_CDN
    connect(network->events(), &NetEvents::cdnAvailabilityUpdated,
            this, &MainWindow::updateAvaliableCdnNum, Qt::QueuedConnection);
#endif
    connect(network->events(), &NetEvents::statusMessageRequested,
            this, &MainWindow::showStatusBarMessage, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::stationNamesReceived, this, [this](const QByteArray &data) {
        if (!hasStationNameCompleter()) {
            setStationNameCompleter(data);
        }
    }, Qt::QueuedConnection);
    connect((network)->query(), &QueryTicket::ticketDataReceived, m_presenter,
            &app::QueryPresenter::onTicketData, Qt::QueuedConnection);
    connect((network)->query(), &QueryTicket::stopStationDataReceived,
            m_stopStations, &app::StopStationFlow::show, Qt::QueuedConnection);
    connect((network)->events(), &NetEvents::frozenTrainChanged, this,
            [this](const QString &trainDesc, bool frozen) {
                if (frozen) {
                    m_frozenTrains.insert(trainDesc);
                } else {
                    m_frozenTrains.remove(trainDesc);
                }
            }, Qt::QueuedConnection);
    connect((network)->query(), &QueryTicket::passengersSnapshotReady, this,
            [this](const QVector<PassengerInfo> &passengers) { m_passengers = passengers; },
            Qt::QueuedConnection);
    connect((network)->query(), &QueryTicket::passengerListsUpdated, this,
            [this](const QStringList &selected, const QStringList &unselected) {
        m_selection->passengerDialog()->clearPassenger();
        for (const QString &passenger : selected) {
            m_selection->passengerDialog()->addSelectedPassenger(passenger);
        }
        for (const QString &passenger : unselected) {
            m_selection->passengerDialog()->addUnSelectedPassenger(passenger);
        }
    }, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::grabToggleRequested,
            m_grab, &app::GrabController::toggle, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::musicToggleRequested,
            m_music, &app::MusicController::toggle, Qt::QueuedConnection);
    connect((network)->pay(), &PayClient::paymentPageOpenRequested, this, [this](const QUrl &url) {
        if (QDesktopServices::openUrl(url)) {
            formatOutput(_("已在浏览器中打开支付页面，请在浏览器中完成支付"));
        } else {
            formatOutput(_("打开支付页面失败，请前往12306网站或12306手机APP完成支付"));
        }
    }, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::midStationNotificationRequested,
            notifyMng, &NotifyManager::notify, Qt::QueuedConnection);
    connect((network)->support(), &SupportClient::updateInfoReceived,
            m_update, &app::UpdateFlow::showUpdateInfo, Qt::QueuedConnection);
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
    QPushButton *pb = new QPushButton;

    QVBoxLayout *rightLayout = new QVBoxLayout;
    pb = new QPushButton(tr("起售查询"));
    connect(pb, &QPushButton::clicked, selltimeDialog, &SellTimeQueryDialog::show);
    rightLayout->addWidget(pb);
    rightLayout->addWidget(m_statusPanel->loginButton());

    settingDialog = new SettingDialog(m_net, this);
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
    connect(action, &QAction::triggered, this, &MainWindow::syncTime);
    menu->addAction(action);

    action = new QAction(tr("&支付未支付的订单"), this);
    action->setStatusTip(tr("支付未支付的订单"));
    connect(action, &QAction::triggered, m_net, [net = m_net]() { net->pay()->queryNoCompleteOrder(); });
    menu->addAction(action);

    action = new QAction(tr("&支付未支付的候补订单"), this);
    action->setStatusTip(tr("支付未支付的候补订单"));
    connect(action, &QAction::triggered, m_net, [net = m_net]() { net->pay()->cqueryQueue(); });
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
        ntp.syncTime((*m_config).generalSetting.timeServer);
    }
}






void MainWindow::updateTableView(QVector<QStringList> allTrain, QVariantMap stationMap)
{
    UserConfig &uc = (*m_config).getUserConfig();

    core::TrainFilter filter;
    filter.showTypes = settingDialog->trainTypeShowVec;
    filter.startHour = (*m_config).generalSetting.startTimeRange1;
    filter.endHour = (*m_config).generalSetting.startTimeRange2;
    filter.showPrice = uc.showTicketPrice;
    filter.grabMode = m_grab->isGrabbing();
    filter.flowBusy = isTicketFlowBusy();

    const core::TrainRowResult result = core::TrainRowBuilder::build(allTrain, stationMap, filter);
    m_table->showRows(result);

    // "已选车次"下拉列表和表格同一批数据；抢票中不碰它，避免拖慢抢票。
    for (const core::TrainRow &row : result.rows) {
        if (row.listable) {
            m_selection->trainNoDialog()->addTrain(
                core::trainLabelWithTime(row.trainCode, row.fromStationName, row.toStationName,
                                         row.startTime, row.arriveTime, row.duration),
                row.trainNo);
        }
    }
    m_selection->trainNoDialog()->addTrainFinish();

    if (filter.computeExtras()) {
        const QString staFromName = uc.staFromName;
        const QString staToName = uc.staToName;
        const QString tourDate = uc.tourDate;
        if (result.shownCount == result.totalCount) {
            formatOutput(_("%1->%2(%3) 共查询到 %4 趟车次, 可预订 %5 趟车次")
                             .arg(staFromName, staToName, tourDate)
                             .arg(result.totalCount)
                             .arg(result.bookableCount));
        } else {
            formatOutput(_("%1->%2(%3) 共查询到 %4 趟车次, 已过滤 %5 趟车次, 可预订 %6 趟车次")
                             .arg(staFromName, staToName, tourDate)
                             .arg(result.totalCount)
                             .arg(result.totalCount - result.shownCount)
                             .arg(result.bookableCount));
        }
    }
}

// 处理查询余票返回结果
void MainWindow::setStationNameCompleter(const QByteArray &nameText)
{
    const StationDirectory dir = parseStationDirectory(nameText);
    if (dir.isEmpty()) {
        qWarning("setStationNameCompleter: 车站目录为空，站点补全不会生效");
        return;
    }
    m_stationDir = dir;
    NetHelper *net = m_net;
    net->post([net, dir]() { net->query()->installStationDirectory(dir); });

    m_query->installCompleters(m_stationDir);
    selltimeDialog->setCompleter(app::QueryPanel::createCompleter(m_stationDir, selltimeDialog));
}

bool MainWindow::hasStationNameCompleter()
{
    return m_query->hasCompleter();
}

void MainWindow::queryTicket()
{
    UserConfig &uc = (*m_config).getUserConfig();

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
            NetHelper *net = m_net;
            net->post([net]() { net->query()->queryTicket(); });
        }
    } else {
        formatOutput(_("出发站或到达站的站点识别码为空！"));
    }
}

bool MainWindow::isTicketFlowBusy() const
{
    return m_net->orderFlowService()->isBusy();
}

void MainWindow::switchTicketShowType()
{
    UserConfig &uc = (*m_config).getUserConfig();
    uc.showTicketPrice = !uc.showTicketPrice;
    m_query->setShowPriceLabel(uc.showTicketPrice);
    if (m_table != nullptr) {
        m_table->applyShowType(uc.showTicketPrice);
    }
}




#ifdef HAS_CDN
void MainWindow::updateAvaliableCdnNum(int num)
{
    m_statusPanel->setCdnCount(num);
}

void MainWindow::getCdn()
{
    if ((*m_config).generalSetting.cdnEnable) {
        NetHelper *net = m_net;
        net->post([net]() { net->support()->getCdn(); });
    }
}
#endif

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
    ctx.isTrainFrozen = [this](const QString &trainLabel) {
        return m_frozenTrains.contains(trainLabel);
    };
    ctx.log = [this](const QString &message) { formatOutput(message); };
    ctx.addCandidateSeatType = [this](QChar code) {
        NetHelper *net = m_net;
        net->post([net, code]() { net->orderFlowService()->addCandidateSeatType(code); });
    };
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
