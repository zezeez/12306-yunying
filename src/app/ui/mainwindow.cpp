#include "app/ui/mainwindow.h"
#include "app/ui/selectionmodel.h"
#include "app/ui/widget/querypanel.h"
#include "app/ui/widget/querypresenter.h"
#include "app/ui/widget/selectionpanel.h"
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
    upgradeMng(nh),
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
    setUpTableView();
    QHBoxLayout *hLayout2 = new QHBoxLayout;
    hLayout2->setSpacing(10);
    hLayout2->addWidget(tableView);
    vLayout->addLayout(hLayout2);

    m_selection = new SelectionPanel(m_net, this, this);

    // 查询结果分派器：解析/分析/提交草稿都在这里，窗口只接收“该渲染什么”。
    m_presenter = new app::QueryPresenter(m_net, m_config, m_selection->selection(),
                                          m_selection->trainNoDialog(), m_selection->seatDialog(), this);
    m_presenter->setGrabStateChecker([this]() { return m_grab != nullptr && m_grab->isGrabbing(); });
    m_presenter->setGrabStopRequest([this]() { if (m_grab != nullptr) { m_grab->toggle(); } });
    m_presenter->setContextBuilder([this]() { return buildSelectionContext(); });
    m_presenter->setTrainAutoAddFilter([this](const QString &startTime) { return canAddNewTrain(startTime); });
    connect(m_presenter, &app::QueryPresenter::logMessage, this, &MainWindow::formatOutput);
    connect(m_presenter, &app::QueryPresenter::clearRowsRequested, this, [this]() {
        QStandardItemModel *model = static_cast<QStandardItemModel *>(tableView->model());
        model->removeRows(0, model->rowCount());
    });
    connect(m_presenter, &app::QueryPresenter::rowsReady, this,
            [this](const QVector<QStringList> &allTrain, const QVariantMap &stationMap) {
                QTimer::singleShot(0, this, [this, allTrain, stationMap]() {
                    updateTableView(allTrain, stationMap);
                });
            });
    // 以主窗口为父对象，关闭主窗口时一起销毁；此前无父对象，析构里也不删，属于泄漏。
    loginDialog = new LoginDialog(m_net, this);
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

    m_statusPanel = new StatusBarPanel(statusBar(), this);
    connect(m_statusPanel, &StatusBarPanel::loginRequested, this, &MainWindow::showLoginDialog);
    connect(m_statusPanel, &StatusBarPanel::logoutRequested, this, &MainWindow::logout);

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
        if (m_remarkDelegate) {
            m_remarkDelegate->setButtonsEnabled(!active);
        }
        if (active) {
            m_selection->passengerDialog()->enterGrabTicketMode();
            m_selection->seatTypeDialog()->enterGrabTicketMode();
            m_selection->trainNoDialog()->enterGrabTicketMode();
            tableView->setContextMenuPolicy(Qt::NoContextMenu);
        } else {
            m_selection->passengerDialog()->exitGrabTicketMode();
            m_selection->seatTypeDialog()->exitGrabTicketMode();
            m_selection->trainNoDialog()->exitGrabTicketMode();
            tableView->setContextMenuPolicy(Qt::CustomContextMenu);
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
    loginDialog->setUp();
    selltimeDialog->setup();
    selltimeDialog->setQueryText((*m_config).userConfig.staFromName);
}

void MainWindow::connectNetHelperEvents()
{
    NetHelper *network = m_net;
    // 各组件自己的网络信号各自接线，主窗口只保留跨组件编排所需的连接。
    m_logDock->wireLogBus(network->logBus());
    loginDialog->wireNetEvents();
    selltimeDialog->wireNetEvents();
    settingDialog->wireNetEvents();
    upgradeMng.wireNetEvents();
    connect(network->events(), &NetEvents::statisticsUpdated, this, [this](const QVector<int> &values) {
        QVector<int> copy = values;
        statChart->update(copy);
    }, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::delayUpdated,
            delayChart, &LineChartView::update, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::networkQualityUpdated,
            this, &MainWindow::updateNetQualityStatus, Qt::QueuedConnection);
    connect((network)->login(), &LoginClient::loginSucceeded,
            this, &MainWindow::uamLogined, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::loginExpired,
            this, &MainWindow::uamNotLogined, Qt::QueuedConnection);
    connect((network)->login(), &LoginClient::logoutSucceeded,
            this, &MainWindow::logoutSuccess, Qt::QueuedConnection);
#ifdef HAS_CDN
    connect(network->events(), &NetEvents::cdnAvailabilityUpdated,
            this, &MainWindow::updateAvaliableCdnNum, Qt::QueuedConnection);
#endif
    connect((network)->login(), &LoginClient::mainWindowShowRequested,
            this, &MainWindow::showMainWindow, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::statusMessageRequested,
            this, &MainWindow::showStatusBarMessage, Qt::QueuedConnection);
    connect(network->events(), &NetEvents::stationNamesReceived, this, [this](const QByteArray &data) {
        if (!hasStationNameCompleter()) {
            setStationNameCompleter(data);
        }
    }, Qt::QueuedConnection);
    connect((network)->query(), &QueryTicket::ticketDataReceived, m_presenter,
            &app::QueryPresenter::onTicketData, Qt::QueuedConnection);
    connect((network)->query(), &QueryTicket::stopStationDataReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        processStopStationReply(copy);
    }, Qt::QueuedConnection);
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
            this, &MainWindow::checkUpdateReply, Qt::QueuedConnection);
}

void MainWindow::updateLoginButtonStatus(bool isLogin)
{
    m_statusPanel->setLoginState(isLogin);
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

void MainWindow::uamLogined()
{
    statusBar()->showMessage(QStringLiteral("当前状态：已登陆"));
    showMainWindow();
    updateLoginButtonStatus(true);
}

void MainWindow::uamNotLogined()
{
    statusBar()->showMessage(QStringLiteral("当前状态：未登陆"));
    showLoginDialog();
    updateLoginButtonStatus(false);
}

void MainWindow::logout()
{
    if (m_grab->isGrabbing()) {
        QMessageBox::StandardButton clicked = QMessageBox::warning(this, tr("确认注销吗？"),
            _("当前正处于抢票模式，注销后将无法抢票！"), QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (clicked == QMessageBox::No)
            return;
    }
    NetHelper *net = m_net;
    net->post([net]() { net->login()->logout(); });
}

void MainWindow::logoutSuccess()
{
    showLoginDialog();
    updateLoginButtonStatus(false);
}


void MainWindow::setRemainTicketColor(QString &remain, QStandardItemModel *model, const QModelIndex &index, bool canCandidate)
{
    // 颜色规则和表格行写入共用一份实现，避免切换余票/票价时两套逻辑走偏。
    app::TrainTableWidget::applySeatColor(remain, model, index, canCandidate);
}

void MainWindow::addTrainToSelected(const QModelIndex &index)
{
    if (!index.isValid()) {
        return;
    }
    m_selection->trainNoDialog()->addSelectedTrain(core::trainLabel(index.data(RemarkTrainCodeRole).toString(),
                                                    index.data(RemarkFromStationRole).toString(),
                                                    index.data(RemarkToStationRole).toString()));
}

bool MainWindow::canAddNewTrain(const QString &trainTime)
{
    if (!(*m_config).grabSetting.acceptNewTrain) {
        return false;
    }
    QStringList hourMinStr = trainTime.split(':');
    if (!hourMinStr.isEmpty()) {
        int hour = hourMinStr[0].toInt();
        if (hour >= (*m_config).grabSetting.newTrainStartHour &&
            hour <= (*m_config).grabSetting.newTrainEndHour) {
            return true;
        }
    }
    return false;
}

void MainWindow::updateTableView(QVector<QStringList> allTrain, QVariantMap stationMap)
{
    if (m_trains == nullptr) {
        return;
    }
    UserConfig &uc = (*m_config).getUserConfig();

    core::TrainFilter filter;
    filter.showTypes = settingDialog->trainTypeShowVec;
    filter.startHour = (*m_config).generalSetting.startTimeRange1;
    filter.endHour = (*m_config).generalSetting.startTimeRange2;
    filter.showPrice = uc.showTicketPrice;
    filter.grabMode = m_grab->isGrabbing();
    filter.flowBusy = isTicketFlowBusy();

    const core::TrainRowResult result = core::TrainRowBuilder::build(allTrain, stationMap, filter);
    m_trains->showRows(result);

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

void MainWindow::queryTrainStopStation()
{
    QItemSelectionModel *modelSelection = tableView->selectionModel();
    QModelIndexList indexList= modelSelection->selectedRows();
    QList<int> columns = {
        ETRAINNOCOL,
        EFROMSTATIONCOL,
        ETOSTATIONCOL
    };
    QList<QString> args;

    if (!indexList.isEmpty()) {
        const QStandardItemModel *itemModel;
        const QStandardItem *item;
        for (auto &col : columns) {
            itemModel = dynamic_cast<const QStandardItemModel *>(indexList[0].model());
            item = dynamic_cast<const QStandardItem *>(itemModel->item(indexList[0].row(), col));
            QString data = item->data(Qt::UserRole).toString();
            if (!data.isEmpty()) {
                args.push_back(data);
            }
        }

        if (args.size() == columns.size()) {
            if (!(*m_config).getUserConfig().tourDate.isEmpty()) {
                args.push_back((*m_config).getUserConfig().tourDate);
                NetHelper *net = m_net;
                net->post([net, args]() { net->query()->queryTrainStopStation(args, EQUERYSTOPSTATIONSHOW); });
            }
        }
    }
}

void MainWindow::processStopStationReply(QVariantMap &data)
{
    QVariantMap data1 = data[_("data")].toMap();
    if (!data.isEmpty()) {
        QStringList headers = {
            _("站序"),
            _("站名"),
            _("到站时间"),
            _("出站时间"),
            _("停靠时间")
        };
        QStringList columnsData = {
                               _("station_no"),
            _("station_name"),
            _("arrive_time"),
            _("start_time"),
            _("stopover_time")
        };
        QString disp;
        QVariantList data2 = data1[_("data")].toList();
        QTableWidget *tw = new QTableWidget(data2.length(), headers.size());
        tw->setHorizontalHeaderLabels(headers);
        tw->setSelectionMode(QAbstractItemView::NoSelection);
        tw->setEditTriggers(QAbstractItemView::NoEditTriggers);

        for (int i = 0; i < data2.length(); i++) {
            QVariantMap data3 = data2[i].toMap();
            QString s;
            if (i == 0) {
                s = data3[_("station_train_code")].toString();
                disp += s + _("  ");
                s = data3[_("start_station_name")].toString();
                disp += s + _("->");
                s = data3[_("end_station_name")].toString();
                disp += s + _("  ");
                s = data3[_("train_class_name")].toString();
                disp += s.isEmpty() ? _("  ") : s + _("  ");
                s = data3[_("service_type")].toString();
                disp += s == '0' ? _("无空调") : _("有空调");
            }
            int j = 0;
            for (auto &column : columnsData) {
                s = data3[column].toString();
                QTableWidgetItem *item = new QTableWidgetItem(s);
                item->setToolTip(s);
                tw->setItem(i, j, item);
                j++;
            }
        }
        QDialog m(this);
        QLabel l(disp);
        QVBoxLayout vlayout;
        if (tw->rowCount()) {
            tw->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            //tw->resizeColumnsToContents();
            vlayout.addWidget(&l);
            vlayout.addWidget(tw);
            m.setLayout(&vlayout);
            m.setWindowTitle(_("停靠站信息"));
            m.resize(350, 250);
            m.exec();
        }
        delete tw;
    }
}

bool MainWindow::isTicketFlowBusy() const
{
    return m_net->orderFlowService()->isBusy();
}

void MainWindow::switchTableTicketShowType(bool showTicketPrice)
{
    QStandardItemModel *model = static_cast<QStandardItemModel *>(tableView->model());
    int rowCount = model->rowCount();
    QVariant data;
    QString text;
    QModelIndex index;
    int role;
    int type;
    const QBrush orange = QBrush(QColor(238, 118, 33));
    const QBrush black = QBrush(QColor(00, 00, 00));

    if (showTicketPrice) {
        role = Qt::ToolTipRole;
    } else {
        role = Qt::WhatsThisRole;
    }

    for (int i = 0; i < rowCount; i++) {
        for (int j = ESPECIALSEATCOL; j < EREMARKCOL; j++) {
            index = model->index(i, j);
            data = index.data(role);

            if (data.isValid()) {
                text = data.toString();
                if (text != '0' && text != _("--")) {
                    model->setData(index, text, Qt::DisplayRole);
                    if (showTicketPrice) {
                        model->setData(index, orange, Qt::ForegroundRole);
                    } else {
                        type = index.data(Qt::UserRole).toInt();
                        setRemainTicketColor(text, model, index, CANCANDIDATE(type));
                    }
                } else {
                    model->setData(index, "--", Qt::DisplayRole);
                    model->setData(index, black, Qt::ForegroundRole);
                }
            } else {
                model->setData(index, "--", Qt::DisplayRole);
                model->setData(index, black, Qt::ForegroundRole);
            }
        }
    }
}

void MainWindow::switchTicketShowType()
{
    UserConfig &uc = (*m_config).getUserConfig();
    uc.showTicketPrice = !uc.showTicketPrice;
    m_query->setShowPriceLabel(uc.showTicketPrice);
    switchTableTicketShowType(uc.showTicketPrice);
}

void MainWindow::resetLoginDialog()
{
    loginDialog->reset();
}

void MainWindow::showLoginDialog()
{
    resetLoginDialog();
    //hide();
    loginDialog->show();
}

void MainWindow::showMainWindow()
{
    loginDialog->hide();
    //show();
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

void MainWindow::checkUpdateReply(const QVariantMap &varMap)
{
    // status = 0 不需要更新
    // status = 1 需要更新
    // status = 2 错误
    int status = varMap[_("status")].toInt();
    QString msg;
    //QString url;
    QVariantMap verInfo;
    //QMessageBox::StandardButton button;
    QLabel *msgLabel;
    QScrollArea *scrollArea;
    QDialog dialog;
    QVBoxLayout vlayout;
    QHBoxLayout hlayout;
    QPushButton yes(tr("是")), no(tr("否"));

    switch (status) {
    case 0:
        break;
    case 1:
        verInfo = varMap[_("verInfo")].toMap();
        upgradeMng.setNewVersion(verInfo[_("version")].toString());
        upgradeMng.setUpgradeUrl(verInfo[_("downloadUrl")].toString());
        msg += _("新版本可用，是否更新？\n");
        msg += _("新版本：\n") + verInfo[_("version")].toString() + _("\n");
        msg += _("当前版本：\n") + _(THISVERSION) + _("\n\n");
        msg += _("更新日志：\n") + verInfo[_("changeLog")].toString() + _("\n");
        msgLabel = new QLabel;
        msgLabel->setText(msg);
        msgLabel->setMargin(10);
        scrollArea = new QScrollArea;
        scrollArea->setWidget(msgLabel);
        vlayout.addWidget(scrollArea);
        connect(&yes, &QPushButton::clicked, this, [&dialog, this]() {
            dialog.close();
            confirmUpdate();
        });
        connect(&no, &QPushButton::clicked, &dialog, [&dialog]() {
            dialog.close();
        });
        hlayout.addStretch();
        hlayout.addWidget(&yes);
        hlayout.addWidget(&no);
        hlayout.addStretch();
        vlayout.addLayout(&hlayout);
        dialog.setLayout(&vlayout);
        dialog.setStyleSheet("QDialog { background-color: #EEE9E9; }"
                             "QLabel { background-color: #F5F5F5; } "
                             "QScrollArea { background-color: #F5F5F5; }");
        dialog.resize(300, 300);
        dialog.exec();

        // msgLabel would be destroyed when destroying scrollArea
        delete scrollArea;

        /*button = QMessageBox::information(this, _("版本更新"), msg, QMessageBox::Yes | QMessageBox::No);
        if (button == QMessageBox::Yes) {
            url = verInfo[_("downloadUrl")].toString();
            QDesktopServices::openUrl(QUrl(url));
        }*/
        break;
    case 2:
        msg = varMap[_("msg")].toString();
        if (!msg.isEmpty()) {
             QMessageBox::warning(this, _("更新失败"), msg);
        }
        break;
    default:
        break;
    }
}

void MainWindow::confirmUpdate()
{
    upgradeMng.prepareUpgrade();
}

void MainWindow::rightMenuSelectTrain()
{
    QItemSelectionModel *modelSelection = tableView->selectionModel();
    QModelIndexList indexList= modelSelection->selectedRows();

    foreach (QModelIndex index, indexList) {
        const QStandardItemModel *itemModel = dynamic_cast<const QStandardItemModel *>(index.model());
        const QStandardItem *item = dynamic_cast<const QStandardItem *>(itemModel->item(index.row(), 0));
        const QStandardItem *item1 = dynamic_cast<const QStandardItem *>(itemModel->item(index.row(), 1));
        const QStandardItem *item2 = dynamic_cast<const QStandardItem *>(itemModel->item(index.row(), 2));
        m_selection->trainNoDialog()->addSelectedTrain(core::trainLabel(item->text(), item1->text(), item2->text()));
    }
}

void MainWindow::rightMenuUnselectTrain()
{
    QItemSelectionModel *modelSelection = tableView->selectionModel();
    QModelIndexList indexList= modelSelection->selectedRows();

    foreach (QModelIndex index, indexList) {
        const QStandardItemModel *itemModel = dynamic_cast<const QStandardItemModel *>(index.model());
        const QStandardItem *item = dynamic_cast<const QStandardItem *>(itemModel->item(index.row(), 0));
        const QStandardItem *item1 = dynamic_cast<const QStandardItem *>(itemModel->item(index.row(), 1));
        const QStandardItem *item2 = dynamic_cast<const QStandardItem *>(itemModel->item(index.row(), 2));
        m_selection->trainNoDialog()->removeSelectedTrain(core::trainLabel(item->text(), item1->text(), item2->text()));
    }
}

void MainWindow::rightMenuSelectTrainAll()
{
    m_selection->trainNoDialog()->addSelectedTrainAll();
}

void MainWindow::rightMenuUnselectTrainAll()
{
    m_selection->trainNoDialog()->clearSelectedTrain();
}

void MainWindow::createRightMenu()
{
    rightMenu = new QMenu;
    QAction *select = new QAction("选中车次",this);
    QAction *unSelect = new QAction("取消选中车次",this);
    QAction *selectAll = new QAction("选中所有车次",this);
    QAction *unSelectAll = new QAction("取消选中所有车次",this);
    QAction *showStopStation = new QAction("显示停靠站信息",this);

    connect(select, &QAction::triggered, this, &MainWindow::rightMenuSelectTrain);
    connect(unSelect, &QAction::triggered, this, &MainWindow::rightMenuUnselectTrain);
    connect(selectAll, &QAction::triggered, this, &MainWindow::rightMenuSelectTrainAll);
    connect(unSelectAll, &QAction::triggered, this, &MainWindow::rightMenuUnselectTrainAll);
    connect(showStopStation, &QAction::triggered, this, &MainWindow::queryTrainStopStation);

    rightMenu->addAction(select);
    rightMenu->addAction(unSelect);
    rightMenu->addAction(selectAll);
    rightMenu->addAction(unSelectAll);
    rightMenu->addAction(showStopStation);
}

void MainWindow::setUpTableView()
{
    tableView = new QTableView;
    QStandardItemModel *model = new QStandardItemModel(tableView);
    tableView->verticalHeader()->setDefaultSectionSize(20);
    tableView->resize(tableView->sizeHint());
    //QCheckBox *checkBoxAll = new QCheckBox;
    //tableView->setCornerWidget(checkBoxAll);
    //tableView->setCornerButtonEnabled(true);
    const QStringList trainTableColumnDesc = { "车次", "出发站", "到达站", "出发时间",
                                               "到达时间", "用时", "商务/特等", "优一等座",
                                               "一等座", "二等座", "高级软卧", "软卧/动卧",
                                               "硬卧", "软座", "硬座", "无座",
                                               "其他", "备注"
    };
    Q_ASSERT(trainTableColumnDesc.size() == ETRAINTABLECOLUMNENDTOTAL);
    /*model->setColumnCount(ETRAINTABLECOLUMNENDTOTAL);
    for (size_t i = 0; i < ETRAINTABLECOLUMNENDTOTAL - 1; ++i) {
        model->setHeaderData(i, Qt::Horizontal, trainTableColumnDesc[i], Qt::DisplayRole);
    }
    model->setHeaderData(ETRAINTABLECOLUMNENDTOTAL - 1, Qt::Horizontal,
                         trainTableColumnDesc[ETRAINTABLECOLUMNENDTOTAL - 1], Qt::EditRole);*/
    model->setHorizontalHeaderLabels(trainTableColumnDesc);

    tableView->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tableView->setSortingEnabled(true);
    tableView->verticalHeader()->hide();
    tableView->setContextMenuPolicy(Qt::CustomContextMenu);  //少这句，右键没有任何反应的。
    //列宽随窗口大小改变而改变，每列平均分配，充满整个表，但是此时列宽不能拖动进行改变
    tableView->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    createRightMenu();  //创建一个右键菜单
    connect(tableView, &QTableView::customContextMenuRequested, this, [&] {
        if (tableView->model()->rowCount()) {
            rightMenu->exec(QCursor::pos());
        }
    });
    tableView->setModel(model);
    m_trains = new app::TrainTableWidget(tableView, this);
    IconDelegate *iconDelegate = new IconDelegate(tableView);
    tableView->setItemDelegate(iconDelegate);
    // 备注列的代理优先于全局代理，只覆盖这一列。
    m_remarkDelegate = new ButtonDelegate(tableView, tableView);
    tableView->setItemDelegateForColumn(EREMARKCOL, m_remarkDelegate);
    tableView->viewport()->setMouseTracking(true);  // 让按钮的悬停态生效
    connect(m_remarkDelegate, &ButtonDelegate::clicked, this, &MainWindow::addTrainToSelected);
    tableView->setWordWrap(false);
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
    // 模型与两个代理都以 tableView 为父对象，删表格时一起释放。
    delete tableView;
}
