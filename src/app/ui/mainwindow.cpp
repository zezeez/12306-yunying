#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "app/data/appdata.h"
#include "completeedit.h"
#include "nethelper.h"
#include "logindialog.h"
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
#include "analysis.h"
#include <QTableWidget>
#include <QCheckBox>
#include <QGroupBox>
#include <QListWidget>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSettings>
#include <QAudioOutput>
#include <QDesktopServices>
#include "icondelegate.h"
#include "version.h"
#include "12306.h"

using namespace Qt;

#define _ QStringLiteral

MainWindow::MainWindow(QWidget *parent) :
    QMainWindow(parent),
    ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    QHBoxLayout *hLayout;
    QLabel *label;

    QWidget *widget = new QWidget(this);
    hLayout = new QHBoxLayout;
    //hLayout->setMargin(10);
    hLayout->setSpacing(20);

    player = nullptr;
    stopMusicTimer = new QTimer;
    connect(stopMusicTimer, &QTimer::timeout, this, [=] () {
        startOrStopPlayMusic();
    });

    hLayout->addWidget(label = new QLabel(tr("出发站: ")));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    hLayout->addWidget(fromStationLe = new CompleteEdit);
    fromStationLe->setPlaceholderText(_("简拼/全拼/汉字"));
    fromStationLe->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    fromStationLe->setMaximumWidth(120);
    connect(fromStationLe, &CompleteEdit::editingFinished, this, &MainWindow::userStartStationChanged);

    hLayout->addWidget(swapStationPb = new QPushButton);
    swapStationPb->setIcon(QIcon(QStringLiteral(":/icon/images/swap.png")));
    connect(swapStationPb, &QPushButton::clicked, this, &MainWindow::swapStation);

    hLayout->addWidget(label = new QLabel(tr("到达站: ")));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    hLayout->addWidget(toStationLe = new CompleteEdit);
    toStationLe->setPlaceholderText(_("简拼/全拼/汉字"));
    toStationLe->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    toStationLe->setMaximumWidth(120);
    connect(toStationLe, &CompleteEdit::editingFinished, this, &MainWindow::userEndStationChanged);

    hLayout->addWidget(new QLabel(tr("日期: ")));
    hLayout->addWidget(tourDateDe = new QDateEdit);
    tourDateDe->setMinimumWidth(105);

    tourDateDe->setCalendarPopup(true);
    connect(tourDateDe, &QDateEdit::dateChanged, this, &MainWindow::userTourDateChanged);
    hLayout->addStretch();

    hLayout->addWidget(queryTicketPb = new QPushButton);
    queryTicketPb->setText(tr("查询"));
    connect(queryTicketPb, &QPushButton::clicked, this, &MainWindow::queryTicket);
    hLayout->addWidget(switchTicketShowTypePb = new QPushButton);
    switchTicketShowTypePb->setText(tr("显示票价"));
    connect(switchTicketShowTypePb, &QPushButton::clicked, this, &MainWindow::switchTicketShowType);
    hLayout->addWidget(playMusicPb = new QPushButton);
    playMusicPb->setText(tr("试听音乐"));
    connect(playMusicPb, &QPushButton::clicked, this, &MainWindow::startOrStopPlayMusic);

    hLayout->addWidget(grabTicketPb = new QPushButton);
    grabTicketPb->setText(tr("开始"));
    connect(grabTicketPb, &QPushButton::clicked, this, &MainWindow::startOrStopGrabTicket);

    QVBoxLayout *vLayout = new QVBoxLayout;
    vLayout->addLayout(hLayout);
    setUpTableView();
    QHBoxLayout *hLayout2 = new QHBoxLayout;
    hLayout2->setSpacing(10);
    hLayout2->addWidget(tableView);
    vLayout->addLayout(hLayout2);

    passengerDialog = new PassengerDialog(this);
    trainNoDialog = new TrainNoDialog(this);
    seatTypeDialog = new SeatTypeDialog(this);
    seatDialog = new SeatDialog(this);
    loginDialog = new LoginDialog;
    selltimeDialog = new SellTimeQueryDialog(this);

    doGrabTicketTimer = new QTimer;
    connect(doGrabTicketTimer, &QTimer::timeout, this, &MainWindow::doGrabTicket);
    fixedTimeGrabTimer = new QTimer;
    connect(fixedTimeGrabTimer, &QTimer::timeout, this, [this]() {
        fixedTimeGrabTimer->stop();
        enterGrabMode();
    });
    updateProgressBarTimer = new QTimer;
    connect(updateProgressBarTimer, &QTimer::timeout, this, [=] {
        int incrVal = grabTicketInterval >> 3;
        nextRequestProgress->setValue(nextRequestProgress->value() + incrVal);
    });

    player = new QMediaPlayer;
    QAudioOutput *output = new QAudioOutput;
    player->setAudioOutput(output);
    player->setSource(QUrl::fromLocalFile(AppConfig::instance().data().generalSetting.musicPath));
    player->setLoops(QMediaPlayer::Infinite);
    output->setVolume(60);

    statChart = new BarChartView(this);
    delayChart = new LineChartView(this);
    delayChart->setTitle(_("时延统计"));
    delayChart->setXSeriesTitle(_("过去/小时"));
    delayChart->setYSeriesTitle(_("ms"));

    skipMaintenanceTimer = new QTimer;
    connect(skipMaintenanceTimer, &QTimer::timeout, this, [this] () {
        startOrStopGrabTicket();
        skipMaintenanceTimer->setInterval(60 * 60 * 4 * 1000);
        skipMaintenanceTimer->start();
    });

    notifyMng = new NotifyManager(this);
    notifyMng->setCloseMode(ECLOSEMANUAL);

    reQueryMidOn = true;

    createDockWidget();

    widget->setLayout(vLayout);
    setCentralWidget(widget);

    createHistoryInfoDialog();

    createUiComponent();

    readSettings();

    setTabOrder(fromStationLe, toStationLe);

    statusBar()->showMessage(QStringLiteral("准备就绪"));
    resize(QSize(1200, 800));
    connectNetHelperEvents();
}

void MainWindow::setUp()
{
    passengerDialog->setUp();
    connect(passengerDialog->dListWidget, &DoubleListWidget::listCountChanged,
            this, &MainWindow::syncSelectedPassengerSnapshot);
    trainNoDialog->setUp();
    seatTypeDialog->setUp();
    loginDialog->setUp();
    selltimeDialog->setup();
    selltimeDialog->setQueryText(AppConfig::instance().data().userConfig.staFromName);
    syncSelectedPassengerSnapshot();
}

void MainWindow::connectNetHelperEvents()
{
    NetHelper *network = NetHelper::instance();
    connect(network, &NetHelper::logMessage,
            this, &MainWindow::formatOutput, Qt::QueuedConnection);
    connect(network, &NetHelper::messageBoxRequested, this,
            [this](int type, const QString &title, const QString &message) {
        if (type == NetHelper::WarningMessage) {
            QMessageBox::warning(loginDialog, title, message, QMessageBox::Ok);
        } else if (type == NetHelper::InformationMessage) {
            QMessageBox::information(loginDialog, title, message, QMessageBox::Ok);
        }
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::statisticsUpdated, this, [this](const QVector<int> &values) {
        QVector<int> copy = values;
        statChart->update(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::delayUpdated,
            delayChart, &LineChartView::update, Qt::QueuedConnection);
    connect(network, &NetHelper::networkQualityUpdated,
            this, &MainWindow::updateNetQualityStatus, Qt::QueuedConnection);
    connect(network, &NetHelper::loginSucceeded,
            this, &MainWindow::uamLogined, Qt::QueuedConnection);
    connect(network, &NetHelper::loginExpired,
            this, &MainWindow::uamNotLogined, Qt::QueuedConnection);
    connect(network, &NetHelper::logoutSucceeded,
            this, &MainWindow::logoutSuccess, Qt::QueuedConnection);
    connect(network, &NetHelper::hideQrCodeTabRequested,
            loginDialog, &LoginDialog::hideQrCodeTab, Qt::QueuedConnection);
    connect(network, &NetHelper::showQrCodeTabRequested,
            loginDialog, &LoginDialog::showQrCodeTab, Qt::QueuedConnection);
    connect(network, &NetHelper::showSmsVerificationRequested,
            loginDialog, &LoginDialog::showSmsVerification, Qt::QueuedConnection);
    connect(network, &NetHelper::hideSmsVerificationRequested,
            loginDialog, &LoginDialog::hideSmsVerification, Qt::QueuedConnection);
    connect(network, &NetHelper::hideUserNamePasswordRequested,
            loginDialog, &LoginDialog::hideUserNamePasswd, Qt::QueuedConnection);
    connect(network, &NetHelper::showUserNamePasswordRequested,
            loginDialog, &LoginDialog::showUserNamePasswd, Qt::QueuedConnection);
    connect(network, &NetHelper::showLoadingQrCodeRequested,
            loginDialog, &LoginDialog::showLoadingQrCode, Qt::QueuedConnection);
    connect(network, &NetHelper::loadedQrCodeReceived,
            loginDialog, &LoginDialog::showLoadedQrCode, Qt::QueuedConnection);
    connect(network, &NetHelper::qrCodeStatusChanged,
            loginDialog, &LoginDialog::updateQrCodeStatus, Qt::QueuedConnection);
    connect(network, &NetHelper::loginReminderChanged, this, [this](const QString &message) {
        loginDialog->remindLabel2->setText(message);
    }, Qt::QueuedConnection);
#ifdef HAS_CDN
    connect(network, &NetHelper::loginServerLocationChanged,
            loginDialog, &LoginDialog::setLoginServerLocation, Qt::QueuedConnection);
    connect(network, &NetHelper::cdnAvailabilityUpdated,
            this, &MainWindow::updateAvaliableCdnNum, Qt::QueuedConnection);
#endif
    connect(network, &NetHelper::mainWindowShowRequested,
            this, &MainWindow::showMainWindow, Qt::QueuedConnection);
    connect(network, &NetHelper::statusMessageRequested,
            this, &MainWindow::showStatusBarMessage, Qt::QueuedConnection);
    connect(network, &NetHelper::stationNamesReceived, this, [this](const QByteArray &data) {
        if (!hasStationNameCompleter()) {
            setStationNameCompleter(data);
        }
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::ticketDataReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        processQueryTicketReply(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::stopStationDataReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        processStopStationReply(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::passengerDialogHideRequested,
            passengerDialog, &PassengerDialog::hide, Qt::QueuedConnection);
    connect(network, &NetHelper::passengerListsUpdated, this,
            [this](const QStringList &selected, const QStringList &unselected) {
        passengerDialog->clearPassenger();
        for (const QString &passenger : selected) {
            passengerDialog->addSelectedPassenger(passenger);
        }
        for (const QString &passenger : unselected) {
            passengerDialog->addUnSelectedPassenger(passenger);
        }
        syncSelectedPassengerSnapshot();
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::grabToggleRequested,
            this, &MainWindow::startOrStopGrabTicket, Qt::QueuedConnection);
    connect(network, &NetHelper::musicToggleRequested,
            this, &MainWindow::startOrStopPlayMusic, Qt::QueuedConnection);
    connect(network, &NetHelper::mailRequested,
            settingDialog, &SettingDialog::sendMail, Qt::QueuedConnection);
    connect(network, &NetHelper::wxNotifyRequested,
            settingDialog, &SettingDialog::sendWxNotify, Qt::QueuedConnection);
    connect(network, &NetHelper::paymentPageOpenRequested, this, [this](const QUrl &url) {
        if (QDesktopServices::openUrl(url)) {
            formatOutput(_("已在浏览器中打开支付页面，请在浏览器中完成支付"));
        } else {
            formatOutput(_("打开支付页面失败，请前往12306网站或12306手机APP完成支付"));
        }
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::midStationNotificationRequested,
            notifyMng, &NotifyManager::notify, Qt::QueuedConnection);
    connect(network, &NetHelper::wxNotifyReplyReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        settingDialog->sendWxNotifyReply(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::wxNotifyStatusReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        settingDialog->queryWxNotifyStatusReply(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::candidateDialogCloseRequested,
            settingDialog, &SettingDialog::closeCandidate, Qt::QueuedConnection);
    connect(network, &NetHelper::saleTimeDataReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        selltimeDialog->queryScNameReply(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::allSaleTimeDataReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        selltimeDialog->queryAllCacheSaleTimeReply(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::lcTimeDataReceived, this, [this](const QVariantMap &data) {
        QVariantMap copy = data;
        selltimeDialog->queryLcTimeReply(copy);
    }, Qt::QueuedConnection);
    connect(network, &NetHelper::updateInfoReceived,
            this, &MainWindow::checkUpdateReply, Qt::QueuedConnection);
    connect(network, &NetHelper::downloadProgressInitialized,
            &upgradeMng, &UpgradeManager::downloadProgressInit, Qt::QueuedConnection);
    connect(network, &NetHelper::downloadFailed,
            &upgradeMng, &UpgradeManager::downloadFailed, Qt::QueuedConnection);
    connect(network, &NetHelper::downloadFinished,
            &upgradeMng, &UpgradeManager::downloadFinished, Qt::QueuedConnection);
    connect(network, &NetHelper::downloadProgressUpdated,
            &upgradeMng, &UpgradeManager::downloadProgress, Qt::QueuedConnection);
}

void MainWindow::syncSelectedPassengerSnapshot()
{
    QStringList names;
    for (const QString &name : passengerDialog->getSelectedPassenger()) {
        names.append(name);
    }
    NetHelper::instance()->setSelectedPassengerNames(names);
}

void MainWindow::updateLoginButtonStatus(bool isLogin)
{
    loginButton->disconnect(SIGNAL(pressed()));

    if (isLogin) {
        connect(loginButton, &QPushButton::pressed, this, &MainWindow::logout);
        loginButton->setText(_("点我注销"));
    } else {
        connect(loginButton, &QPushButton::pressed, this, &MainWindow::showLoginDialog);
        loginButton->setText(_("点我登陆"));
    }
}

void MainWindow::updateLatencyChart(int d)
{
    latencyChart->update(d);
}

void MainWindow::createDockWidget()
{
    QWidget *widget = new QWidget;
    QDockWidget *dock = new QDockWidget;
    dock->setFeatures(QDockWidget::DockWidgetMovable);
    dock->setFeatures(QDockWidget::DockWidgetClosable);

    addDockWidget(Qt::BottomDockWidgetArea, dock);
    dock->resize(dock->sizeHint());

    browser = new QTextBrowser;
    browser->setTextColor(QColor(0, 139, 139));
    browser->setOpenExternalLinks(true);

    latencyChart = new LineChartView;
    latencyChart->legendHide();

    //browser->setMinimumSize(QSize(200, 80));
    QHBoxLayout *layout = new QHBoxLayout;
    QGridLayout *gLayout = new QGridLayout;
    QPushButton *pb = new QPushButton;
    selectedPassengerTipsLabel = new QLabel(tr("已选0/0"));
    pb->setText(tr("选择乘车人"));
    connect(pb, &QPushButton::clicked, passengerDialog, &PassengerDialog::show);
    gLayout->addWidget(pb, 0, 0, 1, 1);
    gLayout->addWidget(selectedPassengerTipsLabel, 0, 1, 1, 1);
    pb = new QPushButton;
    selectedTrainTipsLabel = new QLabel(tr("已选0/0"));
    pb->setText(tr("选择车次"));
    connect(pb, &QPushButton::clicked, trainNoDialog, &TrainNoDialog::show);
    gLayout->addWidget(pb, 1, 0, 1, 1);
    gLayout->addWidget(selectedTrainTipsLabel, 1, 1, 1, 1);
    pb = new QPushButton;
    selectedSeatTypeTipsLabel = new QLabel(tr("已选0/0"));
    pb->setText(tr("选择席别"));
    connect(pb, &QPushButton::clicked, seatTypeDialog, &SeatTypeDialog::show);
    gLayout->addWidget(pb, 2, 0, 1, 1);
    gLayout->addWidget(selectedSeatTypeTipsLabel, 2, 1, 1, 1);
    pb = new QPushButton;
    selectedSeatTipsLabel = new QLabel(tr("已选0/0"));
    pb->setText(tr("选座/铺"));
    connect(pb, &QPushButton::clicked, seatDialog, &SeatDialog::show);
    gLayout->addWidget(pb, 3, 0, 1, 1);
    gLayout->addWidget(selectedSeatTipsLabel, 3, 1, 1, 1);

    QVBoxLayout *rightLayout = new QVBoxLayout;
    pb = new QPushButton(tr("起售查询"));
    connect(pb, &QPushButton::clicked, selltimeDialog, &SellTimeQueryDialog::show);
    rightLayout->addWidget(pb);
    loginButton = new QPushButton(tr("点我登陆"));
    connect(loginButton, &QPushButton::pressed, this, &MainWindow::showLoginDialog);
    rightLayout->addWidget(loginButton);

    settingDialog = new SettingDialog(this);
    settingDialog->setUp();
    pb = new QPushButton(tr("设置"));
    connect(pb, &QPushButton::clicked, settingDialog, &SettingDialog::show);
    rightLayout->addWidget(pb);

    layout->addLayout(gLayout);
    layout->addWidget(browser);
    layout->addWidget(latencyChart);
    layout->addLayout(rightLayout);
    widget->setLayout(layout);
    dock->setWidget(widget);
}

void MainWindow::createHistoryInfoDialog()
{
    historyInfoDialog = new QDialog(this);
    historyInfoBrower = new QTextBrowser;
    historyInfoBrower->setTextColor(QColor(0, 139, 139));
    historyInfoBrower->setOpenExternalLinks(true);
    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->addWidget(historyInfoBrower);
    QHBoxLayout *hlayout = new QHBoxLayout;
    QPushButton *pb = new QPushButton(tr("清空"));
    connect(pb, &QPushButton::clicked, historyInfoBrower, &QTextBrowser::clear);
    hlayout->addStretch();
    hlayout->addWidget(pb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    historyInfoDialog->setLayout(vlayout);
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
    connect(action, &QAction::triggered, NetHelper::instance(), &NetHelper::queryNoCompleteOrder);
    menu->addAction(action);

    action = new QAction(tr("&支付未支付的候补订单"), this);
    action->setStatusTip(tr("支付未支付的候补订单"));
    connect(action, &QAction::triggered, NetHelper::instance(), &NetHelper::cqueryQueue);
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&显示"));

    action = new QAction(tr("&历史提交..."), this);
    action->setStatusTip(tr("查看历史提交记录"));
    connect(action, &QAction::triggered, historyInfoDialog, &QDialog::show);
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

    initStatusBars();
}

void MainWindow::userStartStationChanged()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    struct UserConfig &uc = AppConfig::instance().data().getUserConfig();
    QString staFromStation = fromStationLe->text().trimmed();
    static QString laststaFromCode;

    uc.staFromName = staFromStation;
    uc.staFromCode = sessionData->getStaCode()->value(staFromStation);
    if (uc.staFromCode.isEmpty()) {
        formatOutput(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确").arg(uc.staFromName));
        return;
    }
    if (uc.staFromCode != laststaFromCode) {
        trainNoDialog->clearUnSelectedTrain();
        laststaFromCode = uc.staFromCode;
        reQueryMidOn = true;  // 重新查询中间车站
    }

    QSettings setting;
    setting.setValue(_("query_ticket/from_station_name"), staFromStation);
}

void MainWindow::userEndStationChanged()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    struct UserConfig &uc = AppConfig::instance().data().getUserConfig();
    QString staToStation = toStationLe->text().trimmed();
    static QString lastStaToCode;

    uc.staToName = staToStation;
    uc.staToCode = sessionData->getStaCode()->value(staToStation);
    if (uc.staToCode.isEmpty()) {
        formatOutput(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确").arg(uc.staToName));
        return;
    }
    if (uc.staToCode != lastStaToCode) {
        trainNoDialog->clearUnSelectedTrain();
        lastStaToCode = uc.staToCode;
        reQueryMidOn = true;  // 重新查询中间车站
    }

    QSettings setting;
    setting.setValue(_("query_ticket/to_station_name"), staToStation);
}

void MainWindow::userTourDateChanged(const QDate &date)
{
    QString strDate = date.toString(QStringLiteral("yyyy-MM-dd"));
    AppConfig::instance().data().getUserConfig().tourDate = strDate;
    trainNoDialog->clearUnSelectedTrain();
    QSettings setting;
    setting.setValue(_("query_ticket/tour_date"), strDate);
    reQueryMidOn = true;  // 重新查询中间车站
}

void MainWindow::swapStation()
{
    QString tmp;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    UserConfig &uc = AppConfig::instance().data().getUserConfig();

    tmp = fromStationLe->text();
    fromStationLe->setText(toStationLe->text());
    toStationLe->setText(tmp);

    uc.staFromName.swap(uc.staToName);
    uc.staFromCode.swap(uc.staToCode);
    if (uc.staFromCode.isEmpty()) {
        formatOutput(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确").arg(uc.staFromName));
        return;
    }
    if (uc.staToCode.isEmpty()) {
        formatOutput(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确").arg(uc.staToName));
        return;
    }
    trainNoDialog->clearUnSelectedTrain();
    QSettings setting;
    setting.setValue(_("query_ticket/from_station_name"), uc.staFromName);
    setting.setValue(_("query_ticket/to_station_name"), uc.staToName);
}

void MainWindow::syncTime()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    if (AppConfig::instance().data().generalSetting.autoSyncServerTime) {
        ntp.syncTime(AppConfig::instance().data().generalSetting.timeServer);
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
    if (grabTicketPb->text() == _("停止")) {
        QMessageBox::StandardButton clicked = QMessageBox::warning(this, tr("确认注销吗？"),
            _("当前正处于抢票模式，注销后将无法抢票！"), QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (clicked == QMessageBox::No)
            return;
    }
    NetHelper::instance()->logout();
}

void MainWindow::logoutSuccess()
{
    showLoginDialog();
    updateLoginButtonStatus(false);
}


void MainWindow::setRemainTicketColor(QString &remain, QStandardItemModel *model, const QModelIndex &index, bool canCandidate)
{
    const static QBrush green = QBrush(QColor(144, 238, 144));
    const static QBrush gray = QBrush(QColor(190, 190, 190));
    const static QBrush orange = QBrush(QColor(238, 154, 73));
    const static QBrush black = QBrush(QColor(00, 00, 00));

    if (remain.isEmpty())
        return;

    if (!remain.compare(QStringLiteral("有"))) {
        model->setData(index, green, Qt::ForegroundRole);
    } else if (!remain.compare(QStringLiteral("无"))) {
        model->setData(index, gray, Qt::ForegroundRole);
    } else if (!remain.compare(_("--"))) {
        model->setData(index, black, Qt::ForegroundRole);
    } else {
        if (!canCandidate && !remain.compare(_("候补"))) {
            model->setData(index, gray, Qt::ForegroundRole);
        } else {
            model->setData(index, orange, Qt::ForegroundRole);
        }
    }
}

void MainWindow::addTrainToSelected()
{
    QPushButton *button = dynamic_cast<QPushButton *>(sender());
    //QStandardItemModel *itemModel = static_cast<QStandardItemModel *>(tableView->model());
    //QStandardItem *item = itemModel->item(idx);
    trainNoDialog->addSelectedTrain(_("%1 (%2 %3").arg(button->property("trainCode").toString(),
                                                    button->property("fromStationName").toString(),
                                                    button->property("toStationName").toString()));
}

bool MainWindow::canAddNewTrain(const QString &trainTime)
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    if (!AppConfig::instance().data().grabSetting.acceptNewTrain) {
        return false;
    }
    QStringList hourMinStr = trainTime.split(':');
    if (!hourMinStr.isEmpty()) {
        int hour = hourMinStr[0].toInt();
        if (hour >= AppConfig::instance().data().grabSetting.newTrainStartHour &&
            hour <= AppConfig::instance().data().grabSetting.newTrainEndHour) {
            return true;
        }
    }
    return false;
}

void MainWindow::updateTableView(QVector<QStringList> allTrain, QVariantMap stationMap)
{
    QPushButton *button;
    QStandardItemModel *model = static_cast<QStandardItemModel *>(tableView->model());
    QString curText;
    int trainListSize = allTrain.size();
    int can_booking = 0;
    int i, itemIdx;
    int useTrainListSize = trainListSize;
    QStringList timeStrList;
    QStringList timeStrList2;
    int spendDays, spendTime;
    int hour;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    UserConfig &uc = AppConfig::instance().data().getUserConfig();
    QString staFromName = uc.staFromName;
    QString staToName = uc.staToName;
    QString tourDate = uc.tourDate;

    itemIdx = 0;
    const QBrush blue = QBrush(QColor(99, 184, 255));
    const QBrush violetRed = QBrush(QColor(205, 104, 137));
    const QBrush slateGray = QBrush(QColor(122, 139, 139));
    const QBrush orange = QBrush(QColor(238, 118, 33));
    QVector<int> tableSeatIndexVec(128, 0);
    QVector<QStringList> invalidTrain;
    QString fromStationName, toStationName;
    const QVector<QPair<int, enum TrainInfoEnum>> tableSeatTypeData = {
        QPair<int, enum TrainInfoEnum>(ESPECIALSEATCOL, ETZNUM),
        QPair<int, enum TrainInfoEnum>(ESPECIALSEATCOL, ESWZNUM),
        QPair<int, enum TrainInfoEnum>(EPRIFIRSTPRISEATCOL, EGGNUM),
        QPair<int, enum TrainInfoEnum>(EFIRSTPRISEATCOL, EZYNUM),
        QPair<int, enum TrainInfoEnum>(ESECONDPRISEATCOL, EZENUM),
        QPair<int, enum TrainInfoEnum>(EADVSOFTCROUCHCOL, EGRNUM),
        QPair<int, enum TrainInfoEnum>(ESOFTCROUCHCOL, ERWNUM),
        QPair<int, enum TrainInfoEnum>(EHARDCROUCHCOL, EYWNUM),
        QPair<int, enum TrainInfoEnum>(ESOFTSEATCOL, ERZNUM),
        QPair<int, enum TrainInfoEnum>(EHARDSEATCOL, EYZNUM),
        QPair<int, enum TrainInfoEnum>(ENOSEATCOL, EWZNUM),
        QPair<int, enum TrainInfoEnum>(EOTHERCOL, EQTNUM)
    };

    tableSeatIndexVec[SEATSHANGWU] = ESPECIALSEATCOL;
    tableSeatIndexVec[SEATTEDENG] = ESPECIALSEATCOL;
    tableSeatIndexVec[SEATYXYIDENG] = EPRIFIRSTPRISEATCOL;
    tableSeatIndexVec[SEATYIDENG] = EFIRSTPRISEATCOL;
    tableSeatIndexVec[SEATERDENG] = ESECONDPRISEATCOL;
    tableSeatIndexVec[SEATGAOJIDONGWUO] = EADVSOFTCROUCHCOL;
    tableSeatIndexVec[SEATRUANWUO] = ESOFTCROUCHCOL;
    tableSeatIndexVec[SEATDONGWUO] = EADVSOFTCROUCHCOL;
    tableSeatIndexVec[SEATYIDENGWUO] = ESOFTCROUCHCOL;
    tableSeatIndexVec[SEATERDEWUO] = EHARDCROUCHCOL;
    tableSeatIndexVec[SEATYINGWUO] = EHARDCROUCHCOL;
    tableSeatIndexVec[SEATRRUANZUO] = ESOFTSEATCOL;
    tableSeatIndexVec[SEATYINGZUO] = EHARDSEATCOL;

    model->setRowCount(allTrain.size());

    // tableview批量更新性能优化
    tableView->setUpdatesEnabled(false);  // 关闭更新渲染
    model->blockSignals(true); // 阻止数据变化信号
    // 开始显示到tableview
    for (i = 0; i < allTrain.size(); i++) {
        QStringList &trainInfo = allTrain[i];
        QStringList dwFlag = trainInfo[EDWFLAG].split('#');
        bool isFunXing = dwFlag.length() > 1 && dwFlag[1] == '1';  // 复兴号
        bool isZiNeng = !dwFlag.isEmpty() && dwFlag[0] == '5';  // 智能列车
        bool isDongGan = dwFlag.length() > 5 && dwFlag[5] == 'D';  // 动感号

        char trainCodePrefix = trainInfo[ESTATIONTRAINCODE][0].toLatin1();
        if ((settingDialog->trainTypeShowVec['5'] && isZiNeng) ||
            (settingDialog->trainTypeShowVec['1'] && isFunXing) ||
            (settingDialog->trainTypeShowVec['d'] && isDongGan)) {

        } else {
            if (settingDialog->trainTypeShowVec[trainCodePrefix] == false) {
                if (settingDialog->trainTypeShowVec['O'] == false) {
                    useTrainListSize--;
                    continue;
                }
            }
        }
        if (AppConfig::instance().data().generalSetting.startTimeRange1 != 0 ||
            AppConfig::instance().data().generalSetting.startTimeRange2 != 24) {
            timeStrList = trainInfo[ESTARTTIME].split(':');
            if (!timeStrList.isEmpty()) {
                hour = timeStrList[0].toInt();
                if (hour < AppConfig::instance().data().generalSetting.startTimeRange1 ||
                    hour >= AppConfig::instance().data().generalSetting.startTimeRange2) {
                    useTrainListSize--;
                    continue;
                }
            }
        }

        fromStationName = stationMap.value(trainInfo[EFROMSTATIONTELECODE]).toString();
        toStationName = stationMap.value(trainInfo[ETOSTATIONTELECODE]).toString();

        if (sessionData->runStatus != EGRABTICKET) {
            if (trainInfo[ECANWEBBUY] == _("Y")) {
                can_booking++;
            }
        }
        if ((trainInfo[ECONTROLLEDTRAINFLAG] == _("1") || trainInfo[ECONTROLLEDTRAINFLAG] == _("2"))) {
            invalidTrain.push_back(trainInfo);
            //useTrainListSize--;
            continue;
        }

        curText = trainInfo[ESTATIONTRAINCODE].isEmpty() ?
                      "--" : trainInfo[ESTATIONTRAINCODE];
        if (model->data(model->index(itemIdx, ETRAINNOCOL), Qt::DisplayRole).value<QString>() != curText) {
            model->setData(model->index(itemIdx, ETRAINNOCOL), curText, Qt::DisplayRole);
            model->setData(model->index(itemIdx, ETRAINNOCOL), curText, Qt::ToolTipRole);
            model->setData(model->index(itemIdx, ETRAINNOCOL), blue, Qt::ForegroundRole);
            model->setData(model->index(itemIdx, ETRAINNOCOL), trainInfo[ETRAINNO], Qt::UserRole);
            model->setData(model->index(itemIdx, ETRAINNOCOL), Qt::AlignCenter, Qt::TextAlignmentRole);
        }

        if (model->data(model->index(itemIdx, EFROMSTATIONCOL), Qt::DisplayRole).value<QString>() != fromStationName) {
            model->setData(model->index(itemIdx, EFROMSTATIONCOL), fromStationName, Qt::DisplayRole);
            model->setData(model->index(itemIdx, EFROMSTATIONCOL), fromStationName, Qt::ToolTipRole);
            model->setData(model->index(itemIdx, EFROMSTATIONCOL),
                           trainInfo[EFROMSTATIONTELECODE] == trainInfo[ESTARTSTATIONTELECODE], Qt::DecorationRole);
            model->setData(model->index(itemIdx, EFROMSTATIONCOL), trainInfo[EFROMSTATIONTELECODE], Qt::UserRole);
        }

        if (model->data(model->index(itemIdx, ETOSTATIONCOL), Qt::DisplayRole).value<QString>() != toStationName) {
            model->setData(model->index(itemIdx, ETOSTATIONCOL), toStationName, Qt::DisplayRole);
            model->setData(model->index(itemIdx, ETOSTATIONCOL), toStationName, Qt::ToolTipRole);
            model->setData(model->index(itemIdx, ETOSTATIONCOL),
                           trainInfo[ETOSTATIONTELECODE] == trainInfo[EENDSTATIONTELECODE], Qt::DecorationRole);
            model->setData(model->index(itemIdx, ETOSTATIONCOL), trainInfo[ETOSTATIONTELECODE], Qt::UserRole);
        }


        if (model->data(model->index(itemIdx, ESTARTTIMECOL), Qt::DisplayRole).value<QString>() != trainInfo[ESTARTTIME]) {
            model->setData(model->index(itemIdx, ESTARTTIMECOL), trainInfo[ESTARTTIME], Qt::DisplayRole);
            model->setData(model->index(itemIdx, ESTARTTIMECOL), violetRed, Qt::ForegroundRole);
            model->setData(model->index(itemIdx, ESTARTTIMECOL), Qt::AlignCenter, Qt::TextAlignmentRole);
        }

        if (model->data(model->index(itemIdx, EARRIVETIMECOL), Qt::DisplayRole).value<QString>() != trainInfo[EARRIVETIME]) {
            model->setData(model->index(itemIdx, EARRIVETIMECOL), trainInfo[EARRIVETIME], Qt::DisplayRole);
            model->setData(model->index(itemIdx, EARRIVETIMECOL), violetRed, Qt::ForegroundRole);
            model->setData(model->index(itemIdx, EARRIVETIMECOL), Qt::AlignCenter, Qt::TextAlignmentRole);
        }


        if (sessionData->runStatus == EIDLE) {
            timeStrList = trainInfo[ESTARTTIME].split(':');
            timeStrList2 = trainInfo[ESPENDTIME].split(':');
            spendDays = 0;
            if (timeStrList.size() > 1 && timeStrList2.size() > 1) {
                spendTime = timeStrList[0].toInt() + timeStrList2[0].toInt();
                if (timeStrList[1].toInt() + timeStrList2[1].toInt() > 59) {
                    spendTime++;
                }
                while (spendTime - 24 >= 0) {
                    spendTime -= 24;
                    spendDays++;
                }
            }
            model->setData(model->index(itemIdx, EARRIVETIMECOL), spendDays, Qt::UserRole);
        }

        if (model->data(model->index(itemIdx, EUSEDTIMECOL), Qt::DisplayRole).value<QString>() != trainInfo[ESPENDTIME]) {
            model->setData(model->index(itemIdx, EUSEDTIMECOL), trainInfo[ESPENDTIME], Qt::DisplayRole);
            model->setData(model->index(itemIdx, EUSEDTIMECOL), slateGray, Qt::ForegroundRole);
            model->setData(model->index(itemIdx, EUSEDTIMECOL), Qt::AlignCenter, Qt::TextAlignmentRole);
        }

        for (auto &seatTypeData : tableSeatTypeData) {
            bool canCandidate = false;
            curText = trainInfo[seatTypeData.second].isEmpty() ? _("--") :
                          trainInfo[seatTypeData.second];
            if (seatTypeData.first == ESWZNUM) {
                if (trainInfo[seatTypeData.second].isEmpty() ||
                    trainInfo[seatTypeData.second] == _("无") ||
                    trainInfo[seatTypeData.second] == _("0")) {
                    continue;
                }
            }
            if (!trainInfo[ESECRETSTR].isEmpty() && trainInfo[ECANDIDATETRAINFLAG] == _("1") &&
                curText == _("无")) {
                if (seatTypeData.second != EWZNUM && seatTypeData.second != EQTNUM) {
                    curText = _("候补");
                    QChar c = seatTypeNoToCode(seatTypeData.second);
                    if (c != '0' && !trainInfo[ECANDIDATESEATLIMIT].contains(c)) {
                        canCandidate = true;
                    }
                }
            }
            int type = 0;
            if (model->data(model->index(itemIdx, seatTypeData.first), Qt::DisplayRole).value<QString>() != curText) {

                SETCANCANDIDATE(type, canCandidate);
                model->setData(model->index(itemIdx, seatTypeData.first), curText, Qt::DisplayRole);
                setRemainTicketColor(curText, model, model->index(itemIdx, seatTypeData.first), canCandidate);
                model->setData(model->index(itemIdx, seatTypeData.first), curText, Qt::WhatsThisRole);
                model->setData(model->index(itemIdx, seatTypeData.first), Qt::AlignCenter, Qt::TextAlignmentRole);

                if (seatTypeData.first == EOTHERCOL) {
                    SETFUXING(type, isFunXing);
                    SETZINENG(type, isZiNeng);
                    SETDONGGAN(type, isDongGan);
                }
                model->setData(model->index(itemIdx, seatTypeData.first), type, Qt::UserRole);
            }
        }

        button = dynamic_cast<QPushButton *>(tableView->indexWidget(model->index(itemIdx, EREMARKCOL)));
        if (!button) {
            button = new QPushButton;
            connect(button, &QPushButton::clicked, this, &MainWindow::addTrainToSelected);
            tableView->setIndexWidget(model->index(itemIdx, EREMARKCOL), button);
        }
        curText = trainInfo[ETEXTINFO];
        if (curText != _("预订")) {
            if (curText.endsWith(_("<br/>"))) {
                curText.remove(_("<br/>"));
            }
            if (curText.endsWith(_("起售"))) {
                curText.remove(_("起售"));
            }
            if (curText.length() > 4) {
                button->setToolTip(curText);
            }
        }

        if (button->text() != curText) {
            button->setText(curText);
        }
        if (sessionData->runStatus != EIDLE) {
            //button->setStyleSheet(QStringLiteral("QPushButton { background-color: #A9A9A9; color: #4F4F4F; }"));
            button->setEnabled(false);
        } else {
            //button->setStyleSheet(QStringLiteral("QPushButton { color: #1C86EE; }"));
            button->setProperty("fromStationName", fromStationName);
            button->setProperty("toStationName", toStationName);
            button->setProperty("trainCode", trainInfo[ESTATIONTRAINCODE]);
        }

        // 席别余票分析，显示余票
        if (sessionData->runStatus == EIDLE) {
            QString &ypInfoNew = trainInfo[EYPINFONEW];
            int ypInfoNewSize = ypInfoNew.size();
            int col;

            for (int j = 0; j < ypInfoNewSize; j += 10) {
                if (j + 10 > ypInfoNewSize) {
                    break;
                }
                int price = ypInfoNew.sliced(j + 1, 5).toInt();
                float price2 = price / 10.0;
                int dd = ypInfoNew.sliced(j + 6, 4).toInt();
                char t = ypInfoNew[j].toLatin1();
                //QMap<char, QStandardItem *>::ConstIterator it =
                //tableSeatTypeItemsMap.constFind(t);
                col = tableSeatIndexVec[t];
                if (col) {
                    if (model->data(model->index(itemIdx, col), Qt::DisplayRole).value<QString>() != _("__")) {
                        model->setData(model->index(itemIdx, col), price2, Qt::ToolTipRole);
                        if (uc.showTicketPrice) {
                            model->setData(model->index(itemIdx, col), price2, Qt::DisplayRole);
                            model->setData(model->index(itemIdx, col), orange, Qt::ForegroundRole);
                        }
                    }
                } else {
                    // 其他
                    if (dd < 3000) {
                        if (model->data(model->index(itemIdx, EOTHERCOL), Qt::DisplayRole).value<QString>() != _("__")) {
                            model->setData(model->index(itemIdx, EOTHERCOL), price2, Qt::ToolTipRole);
                            if (uc.showTicketPrice) {
                                model->setData(model->index(itemIdx, EOTHERCOL), price2, Qt::DisplayRole);
                                model->setData(model->index(itemIdx, EOTHERCOL), orange, Qt::ForegroundRole);
                            }
                        }
                    }
                }
                // 无座
                if (dd >= 3000) {
                    if (model->data(model->index(itemIdx, ENOSEATCOL), Qt::DisplayRole).value<QString>() != _("__")) {
                        model->setData(model->index(itemIdx, ENOSEATCOL), price2, Qt::ToolTipRole);
                        if (uc.showTicketPrice) {
                            model->setData(model->index(itemIdx, ENOSEATCOL), price2, Qt::DisplayRole);
                            model->setData(model->index(itemIdx, ENOSEATCOL), orange, Qt::ForegroundRole);
                        }
                    }
                }
            }

            trainNoDialog->addTrain(_("%1 (%2 %3 %4-%5 %6)").arg(trainInfo[ESTATIONTRAINCODE],
                                                                 fromStationName,
                                                                 toStationName,
                                                                 trainInfo[ESTARTTIME],
                                                                 trainInfo[EARRIVETIME],
                                                                 trainInfo[ESPENDTIME]), trainInfo[ETRAINNO]);
        }

        itemIdx++;
    }
    trainNoDialog->addTrainFinish();
    // 列车运行图调整的列车
    int invalidTrainSize = invalidTrain.size();
    const QBrush black = QBrush(QColor(00, 00, 00));

    for (i = 0; i < invalidTrainSize; i++) {
        QStringList &trainInfo = invalidTrain[i];
        QString curText = trainInfo[ESTATIONTRAINCODE].isEmpty() ?
                              "--" : trainInfo[ESTATIONTRAINCODE];
        if (model->data(model->index(itemIdx, ETRAINNOCOL), Qt::DisplayRole).value<QString>() != curText) {
            model->setData(model->index(itemIdx, ETRAINNOCOL), curText, Qt::DisplayRole);
            model->setData(model->index(itemIdx, ETRAINNOCOL), Qt::AlignCenter, Qt::TextAlignmentRole);
            model->setData(model->index(itemIdx, ETRAINNOCOL), curText, Qt::ToolTipRole);
        }

        fromStationName = stationMap.value(trainInfo[EFROMSTATIONTELECODE]).toString();
        if (model->data(model->index(itemIdx, EFROMSTATIONCOL), Qt::DisplayRole).value<QString>() != fromStationName) {
            model->setData(model->index(itemIdx, EFROMSTATIONCOL), fromStationName, Qt::DisplayRole);
            model->setData(model->index(itemIdx, EFROMSTATIONCOL), fromStationName, Qt::ToolTipRole);
        }

        toStationName = stationMap.value(trainInfo[ETOSTATIONTELECODE]).toString();
        if (model->data(model->index(itemIdx, ETOSTATIONCOL), Qt::DisplayRole).value<QString>() != toStationName) {
            model->setData(model->index(itemIdx, ETOSTATIONCOL), toStationName, Qt::DisplayRole);
            model->setData(model->index(itemIdx, ETOSTATIONCOL), toStationName, Qt::ToolTipRole);
        }

        for (int k = ESTARTTIMECOL; k < EREMARKCOL; k++) {
            model->setData(model->index(itemIdx, k), _("--"), Qt::DisplayRole);
            model->setData(model->index(itemIdx, k), Qt::AlignCenter, Qt::TextAlignmentRole);
            model->setData(model->index(itemIdx, k), black, Qt::ForegroundRole);
        }
        QPushButton *button = dynamic_cast<QPushButton *>(tableView->indexWidget(model->index(itemIdx, EREMARKCOL)));
        if (button) {
            disconnect(button, &QPushButton::clicked, this, &MainWindow::addTrainToSelected);
            tableView->setIndexWidget(model->index(itemIdx, EREMARKCOL), nullptr);
        }

        model->setData(model->index(itemIdx, EREMARKCOL), trainInfo[ETEXTINFO], Qt::DisplayRole);
        model->setData(model->index(itemIdx, EREMARKCOL), Qt::AlignCenter, Qt::TextAlignmentRole);
        model->setData(model->index(itemIdx, EREMARKCOL), trainInfo[ETEXTINFO], Qt::ToolTipRole);
        itemIdx++;
    }
    model->blockSignals(false); // 恢复信号
    tableView->setUpdatesEnabled(true);
    //tableView->viewport()->update();  // 触发一次重绘

    if (sessionData->runStatus == EIDLE) {
        if (useTrainListSize == trainListSize) {
            formatOutput(_("%1->%2(%3) 共查询到 %4 趟车次, 可预订 %5 趟车次").
                         arg(staFromName, staToName, tourDate).arg(trainListSize).arg(can_booking));
        } else {
            formatOutput(_("%1->%2(%3) 共查询到 %4 趟车次, 已过滤 %5 趟车次, 可预订 %6 趟车次").
                         arg(staFromName, staToName, tourDate).arg(trainListSize)
                             .arg(trainListSize - useTrainListSize).arg(can_booking));
        }
    }
}

// 处理查询余票返回结果
void MainWindow::processQueryTicketReply(QVariantMap &data)
{
    QStandardItemModel *model = static_cast<QStandardItemModel *>(tableView->model());
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    UserConfig &uc = AppConfig::instance().data().getUserConfig();
    QString staFromName = uc.staFromName;
    QString staToName = uc.staToName;
    QString tourDate = uc.tourDate;
    QVariantMap stationMap = data[_("map")].toMap();

    // 已经下单成功了，不处理后续返回的查询结果
    if (sessionData->lastRunSuccess) {
        return;
    }
    if (stationMap.isEmpty()) {
        //formatOutput(_("查询失败，返回站点信息为空"));
        formatOutput(_("%1->%2(%3) 共查询到 0 趟车次, 可预订 0 趟车次")
                         .arg(staFromName, staToName, tourDate));
        model->removeRows(0, model->rowCount());
        return;
    }
    QVariantList resultList = data[_("result")].toList();
    if (resultList.isEmpty()) {
        //formatOutput(_("查询失败，返回结果为空"));
        formatOutput(_("%1->%2(%3) 共查询到 0 趟车次, 可预订 0 趟车次")
                         .arg(staFromName, staToName, tourDate));
        model->removeRows(0, model->rowCount());
        return;
    }

    int can_booking = 0;
    int i;

    QVector<QStringList> allTrain;
    QVector<QStringList> availableTrain;
    QVector<QStringList> candidateTrain;
    QString fromStationName, toStationName;

    TrainInfoParseOptions parseOptions;
    parseOptions.minimumFields = ETRAININFOMAX;
    parseOptions.requireTrainCode = true;
    allTrain = TrainInfoParser::parseList(resultList, parseOptions);

    // 抢票模式先分析车票再渲染，防止渲染浪费时间
    if (sessionData->runStatus == EGRABTICKET) {
        for (i = 0; i < allTrain.size(); i++) {
            QStringList &trainInfo = allTrain[i];

            if (trainInfo[ESECRETSTR].isEmpty()) {
                continue;
            }

            if (trainInfo[ECANWEBBUY] == _("Y")) {
                if (sessionData->runStatus == EGRABTICKET) {
                    availableTrain.push_back(trainInfo);
                    // 增开列车
                    QString trainDesc = _("%1 (%2 %3 %4-%5 %6)").arg(trainInfo[ESTATIONTRAINCODE],
                                                                                 fromStationName,
                                                                                 toStationName,
                                                                                 trainInfo[ESTARTTIME],
                                                                                 trainInfo[EARRIVETIME],
                                                                                 trainInfo[ESPENDTIME]);
                    if (!trainNoDialog->hasTrain(trainDesc)) {
                        if (canAddNewTrain(trainInfo[ESTARTTIME])) {
                            // 选了接受增开列车，自动加到已选列表
                            trainNoDialog->addTrain(trainDesc, trainInfo[ETRAINNO]);
                            trainNoDialog->addSelectedTrain(_("%1 (%2 %3").arg(trainInfo[ESTATIONTRAINCODE],
                                                                               fromStationName,
                                                                               toStationName));
                        }
                    }
                }
                can_booking++;
            }
            if (AppConfig::instance().data().candidateSetting.isCandidate) {
                candidateTrain.push_back(trainInfo);
            }
        }
        formatOutput(_("%1->%2(%3) 共查询到 %4 趟车次, 可预订 %5 趟车次").
                     arg(staFromName, staToName, tourDate).arg(allTrain.size()).arg(can_booking));
        Analysis candidateAnalysis(candidateTrain);
        const QList<QString> &candidateSeatTypes = seatTypeDialog->getSelectedSeatType();
        const QSet<QString> &selectedTrains = trainNoDialog->getSelectedTrainSet();
        auto mayCandidate = [&](Analysis &analysis) {
            QStringList messages;
            CandidateDateInfo candidateInfo;
            bool result = analysis.mayCandidate(stationMap, AppConfig::instance().data().getUserConfig().tourDate,
                                                candidateSeatTypes, selectedTrains, messages,
                                                &candidateInfo);
            for (const QString &message : messages) {
                formatOutput(message);
            }
            if (result) {
                NetHelper::instance()->candidateEntry(candidateInfo);
            }
            return result;
        };
        int trainNoIdx = -1;
        bool hasCandidate = false;

        if (AppConfig::instance().data().candidateSetting.isCandidate &&
            AppConfig::instance().data().candidateSetting.onlyCandidate) {
            if (sessionData->candidateRunStatus == ESUBMITCANDIDATESUCCESS) {
                // 结束任务
                startOrStopGrabTicket();
            }
            mayCandidate(candidateAnalysis);
        } else {
            if (AppConfig::instance().data().candidateSetting.isCandidate && AppConfig::instance().data().candidateSetting.prioCandidate) {
                hasCandidate = mayCandidate(candidateAnalysis);
            }

            if (can_booking && !hasCandidate) {
                Analysis ana(availableTrain);
                std::pair<QString, QString> ticketStr;
                QVector<QPair<QString, QChar>> submitSeatType;
                trainNoIdx = ana.analysisTrain(ticketStr, submitSeatType, stationMap);
                if (trainNoIdx != -1) {
                    if (!ticketStr.first.isEmpty() && !ticketStr.second.isEmpty()) {
                        sessionData->submitTicketInfo.trainCode = availableTrain[trainNoIdx][ESTATIONTRAINCODE];
                        sessionData->submitTicketInfo.trainNo = availableTrain[trainNoIdx][ETRAINNO];
                        sessionData->submitTicketInfo.secretStr = availableTrain[trainNoIdx][ESECRETSTR];
                        sessionData->submitTicketInfo.ypDetailInfo = availableTrain[trainNoIdx][EYPINFO];
                        sessionData->submitTicketInfo.date = tourDate;
                        sessionData->submitTicketInfo.startSTationName = stationMap.value(availableTrain[trainNoIdx]
                                                                                               [ESTARTSTATIONTELECODE])
                                                                    .toString();
                        sessionData->submitTicketInfo.endStationName = stationMap.value(availableTrain[trainNoIdx]
                                                                                             [EENDSTATIONTELECODE])
                                                                  .toString();
                        sessionData->submitTicketInfo.fromStationCode = availableTrain[trainNoIdx][EFROMSTATIONTELECODE];
                        sessionData->submitTicketInfo.fromStationName = stationMap.value(availableTrain[trainNoIdx]
                                                                                              [EFROMSTATIONTELECODE])
                                                                   .toString();
                        sessionData->submitTicketInfo.toStationCode = availableTrain[trainNoIdx][ETOSTATIONTELECODE];
                        sessionData->submitTicketInfo.toStationName = stationMap.value(availableTrain[trainNoIdx]
                                                                                            [ETOSTATIONTELECODE])
                                                                 .toString();
                        sessionData->submitTicketInfo.fromTime = availableTrain[trainNoIdx][ESTARTTIME];
                        sessionData->submitTicketInfo.toTime = availableTrain[trainNoIdx][EARRIVETIME];
                        sessionData->submitTicketInfo.travelTime = availableTrain[trainNoIdx][ESPENDTIME];
                        sessionData->submitTicketInfo.submitSeatType = submitSeatType;
                        sessionData->submitTicketInfo.passengerTicketInfo = ticketStr.first;
                        sessionData->submitTicketInfo.oldPassengerTicketInfo = ticketStr.second;
                        sessionData->submitTicketInfo.bedLevelInfo = availableTrain[trainNoIdx][EBEDLEVELINFO];
                        sessionData->submitTicketInfo.seatDiscountInfo = availableTrain[trainNoIdx][ESEATDISCOUNTINFO];
                        sessionData->setRunStatus(ESUBMITORDER);
                        syncSelectedPassengerSnapshot();
                        const QChar seatType = submitSeatType.isEmpty() ?
                                                   QChar() : submitSeatType.first().second;
                        const QString seats = submitSeatType.isEmpty() ?
                                                  QString() : seatDialog->getChoosedSeats(seatType);
                        NetHelper *network = NetHelper::instance();
                        network->setSeatSelectionSnapshot(seatType, seats,
                                                          seatDialog->getChoosedBeds(BEDLOW),
                                                          seatDialog->getChoosedBeds(BEDMIDDLE),
                                                          seatDialog->getChoosedBeds(BEDHIGH));
                        // 提交订单入口
                        network->checkUser();
                    } else {
                        formatOutput(_("生成车票提交信息失败"));
                    }
                } else {
                    if (AppConfig::instance().data().grabSetting.queryMidStation && reQueryMidOn) {
                        reQueryMidOn = false;
                        NetHelper *nh = NetHelper::instance();
                        if (!nh->midTrain.isEmpty()) {
                            nh->midTrain.clear();
                        }
                        nh->midTrain.initTrain(trainNoDialog->getSelectedTrainList(),
                                                trainNoDialog->getTrainNoMap(),
                                                seatTypeDialog->getSelectedSeatType(),
                                                passengerDialog->getSelectedPassenger().size());
                        nh->midTrain.start();
                    }
                }
            }
            if (AppConfig::instance().data().candidateSetting.isCandidate &&
                !AppConfig::instance().data().candidateSetting.prioCandidate &&
                trainNoIdx == -1) {
                mayCandidate(candidateAnalysis);
            }
        }
    }

    QMetaObject::invokeMethod(this, "updateTableView", Qt::QueuedConnection, Q_ARG(QVector<QStringList>, allTrain), Q_ARG(QVariantMap, stationMap));
}

void MainWindow::setStationNameCompleter(const QByteArray &nameText)
{
    InputCompleter *ic, *ic2, *ic3;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    UserConfig &uc = AppConfig::instance().data().getUserConfig();

    ic = new InputCompleter(this);
    ic->setStationData(nameText);
    ic->setCaseSensitivity((Qt::CaseInsensitive));
    fromStationLe->setCompleter(ic);
    ic->popup()->setStyleSheet("background-color: #F5F5F5;\
                               color: #000000;\
                               border: 1px solid #BEBEBE;\
                               border-radius: 5px;\
                               padding: 2px 2px 2px 2px;\
                               min-width: 8px;\
                               font: 13px \"Arial\";");
    if (!uc.staFromName.isEmpty() && uc.staFromCode.isEmpty()) {
        uc.staFromCode = sessionData->getStaCode()->value(uc.staFromName);
    }

    ic2 = new InputCompleter(ic);
    *ic2 = *ic;
    ic2->setCaseSensitivity((Qt::CaseInsensitive));
    toStationLe->setCompleter(ic2);
    ic2->popup()->setStyleSheet("background-color: #F5F5F5;\
                               color: #000000;\
                               border: 1px solid #BEBEBE;\
                               border-radius: 5px;\
                               padding: 2px 2px 2px 2px;\
                               min-width: 8px;\
                               font: 13px \"Arial\";");
    if (!uc.staToName.isEmpty() && uc.staToCode.isEmpty()) {
        uc.staToCode = sessionData->getStaCode()->value(uc.staToName);
    }
    ic3 = new InputCompleter(ic);
    *ic3 = *ic;
    ic3->setCaseSensitivity((Qt::CaseInsensitive));
    selltimeDialog->setCompleter(ic3);
    ic3->popup()->setStyleSheet("background-color: #F5F5F5;\
                                color: #000000;\
                                border: 1px solid #BEBEBE;\
                                border-radius: 5px;\
                                padding: 2px 2px 2px 2px;\
                                min-width: 8px;\
                                font: 13px \"Arial\";");
}

bool MainWindow::hasStationNameCompleter()
{
    return fromStationLe->completer() != nullptr && toStationLe->completer() != nullptr;
}

void MainWindow::queryTicket()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    UserConfig &uc = AppConfig::instance().data().getUserConfig();

    if (uc.staFromCode.isEmpty()) {
        formatOutput(_("请先填写出发站！"));
        return;
    }
    if (uc.staToName.isEmpty()) {
        formatOutput(_("请先填写到达站！"));
        return;
    }

    if (!uc.staFromCode.isEmpty() && !uc.staToCode.isEmpty()) {
        if (sessionData->runStatus == EGRABTICKET || sessionData->runStatus == EIDLE) {
            NetHelper::instance()->queryTicket();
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
    SessionData *sessionData = &NetHelper::instance()->sessionData();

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
            if (!AppConfig::instance().data().getUserConfig().tourDate.isEmpty()) {
                args.push_back(AppConfig::instance().data().getUserConfig().tourDate);
                NetHelper::instance()->queryTrainStopStation(args, EQUERYSTOPSTATIONSHOW);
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

void MainWindow::enterGrabTicketMode()
{
    QStandardItemModel *model = static_cast<QStandardItemModel *>(tableView->model());
    int rowcount = model->rowCount();
    QPushButton *pb;

    for (int i = 0; i < rowcount; i++) {
        pb = static_cast<QPushButton *>(tableView->indexWidget(model->index(i, EREMARKCOL)));
        if (pb) {
            pb->setEnabled(false);
        }
    }
}

void MainWindow::exitGrabTicketMode()
{
    QStandardItemModel *model = static_cast<QStandardItemModel *>(tableView->model());
    int rowcount = model->rowCount();
    QPushButton *pb;

    for (int i = 0; i < rowcount; i++) {
        pb = static_cast<QPushButton *>(tableView->indexWidget(model->index(i, EREMARKCOL)));
        if (pb) {
            pb->setEnabled(true);
        }
    }
}

void MainWindow::enterGrabMode()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    UserConfig &uc = AppConfig::instance().data().getUserConfig();
    sessionData->setRunStatus(EGRABTICKET);
    sessionData->candidateRunStatus = EGRABCANDIDATETICKET;
    grabTicketPb->setText(tr("停止"));
    fromStationLe->setEnabled(false);
    toStationLe->setEnabled(false);
    swapStationPb->setEnabled(false);
    tourDateDe->setEnabled(false);

    doGrabTicketTimer->setInterval(1000);
    doGrabTicketTimer->start();
    updateProgressBarTimer->start(100);
    grabTicketInterval = 1000;
    if (uc.showTicketPrice) {
        switchTicketShowType();
    }
    queryTicketPb->setEnabled(false);
    switchTicketShowTypePb->setEnabled(false);
    passengerDialog->enterGrabTicketMode();
    seatTypeDialog->enterGrabTicketMode();
    trainNoDialog->enterGrabTicketMode();
    tableView->setContextMenuPolicy(Qt::NoContextMenu);
    enterGrabTicketMode();

    QDateTime cur = QDateTime::currentDateTime();
    QDateTime end = cur;
    if (cur.time().hour() != 0) {
        if (cur.date().dayOfWeek() != 2) {
            end = cur.addDays(1);
            end.setTime(QTime(1, 0, 0));
        } else {
            // 周二 23:30 之后进入维护窗口，本次抓票在维护开始前停下
            end.setTime(QTime(23, 30, 0));
        }
    } else {
        end.setTime(QTime(1, 0, 0));
    }

    qint64 interval = cur.secsTo(end);
    if (interval > 0) {
        skipMaintenanceTimer->setInterval(interval * 1000);
        skipMaintenanceTimer->start();
    }
}

void MainWindow::exitGrabMode()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    sessionData->setRunStatus(EIDLE);
    sessionData->candidateRunStatus = EIDLE;
    NetHelper::instance()->stopTicketFlows();
    grabTicketPb->setText(tr("开始"));
    fromStationLe->setEnabled(true);
    toStationLe->setEnabled(true);
    swapStationPb->setEnabled(true);
    tourDateDe->setEnabled(true);

    doGrabTicketTimer->stop();
    updateProgressBarTimer->stop();
    grabTicketInterval = 0;

    queryTicketPb->setEnabled(true);
    switchTicketShowTypePb->setEnabled(true);
    passengerDialog->exitGrabTicketMode();
    seatTypeDialog->exitGrabTicketMode();
    trainNoDialog->exitGrabTicketMode();
    tableView->setContextMenuPolicy(Qt::CustomContextMenu);
    exitGrabTicketMode();

    if (skipMaintenanceTimer->isActive()) {
        skipMaintenanceTimer->stop();
    }
}

void MainWindow::prepareGrabTicket(bool status)
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();

    if (status) {
        if (AppConfig::instance().data().grabSetting.fixedTimeGrab) {
            QDateTime now = QDateTime::currentDateTime();
            QDateTime end(now);
            QStringList dateList = AppConfig::instance().data().grabSetting.grabTicketDate.split('-');
            if (dateList.size() > 1) {
                end.setDate(QDate(now.date().year(), dateList[0].toInt(), dateList[1].toInt()));
            }
            end.setTime(QTime(AppConfig::instance().data().grabSetting.grabTicketHour,
                              AppConfig::instance().data().grabSetting.grabTicketMinute,
                              AppConfig::instance().data().grabSetting.grabTicketSecond));
            qint64 secs = now.secsTo(end);
            if (secs > 0) {
                fixedTimeGrabTimer->setInterval(secs * 1000);
                fixedTimeGrabTimer->start();
                formatOutput(_("定时抢票模式，已设置定时抢票时间为%1").arg(end.toString(_("yyyy-MM-dd hh:mm:ss"))));
                if (settingDialog->setQueryTicketMode(EFIXEDTIME)) {
                    formatOutput(_("刷票模式已自动切换为定时抢票模式"));
                }
                grabTicketPb->setText(tr("停止"));
                return;
            }
        }
        enterGrabMode();
        if (settingDialog->isFixedTimeMode() &&
            settingDialog->setQueryTicketMode(ESHORTINTERVAL)) {
            formatOutput(_("刷票模式已自动切换为默认模式"));
        }
        NetHelper::instance()->getLoginConf();
    } else {
        if (fixedTimeGrabTimer->isActive()) {
            fixedTimeGrabTimer->stop();
            grabTicketPb->setText(tr("开始"));
            return;
        }
        exitGrabMode();
    }
}

bool MainWindow::promptBeforeStartGrab()
{
    QString prompt;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    prompt += _("候补：");
    if (AppConfig::instance().data().candidateSetting.isCandidate) {
        prompt += _("<b>已启用</b><br>");
    } else {
        prompt += _("未启用<br>");
    }
    prompt += _("定时抢票：");
    if (AppConfig::instance().data().grabSetting.fixedTimeGrab) {
        prompt += _("<b>%1 %2:%3:%4</b><br><br>").arg(AppConfig::instance().data().grabSetting.grabTicketDate)
                      .arg(AppConfig::instance().data().grabSetting.grabTicketHour, 2, 10, QLatin1Char('0'))
                      .arg(AppConfig::instance().data().grabSetting.grabTicketMinute, 2, 10, QLatin1Char('0'))
                      .arg(AppConfig::instance().data().grabSetting.grabTicketSecond, 2, 10, QLatin1Char('0'));
    } else {
        prompt += _("未启用<br><br>");
    }

    prompt += _("日期：%1<br>").arg(AppConfig::instance().data().userConfig.tourDate);
    prompt += _("起始站：%1<br>").arg(AppConfig::instance().data().userConfig.staFromName);
    prompt += _("到达站：%1<br><br>").arg(AppConfig::instance().data().userConfig.staToName);
    prompt += _("乘车人：");
    const QList<QString> &passengers = passengerDialog->getSelectedPassenger();
    for (auto &p : passengers) {
        prompt += p + _("、");
    }
    prompt.truncate(prompt.length() - 1);

    prompt += _("<br>席别：");
    const QList<QString> &seatType = seatTypeDialog->getSelectedSeatType();
    for (auto &s : seatType) {
        prompt += s + _("、");
    }
    prompt.truncate(prompt.length() - 1);

    prompt += _("<br>车次：");
    const QList<QString> &train = trainNoDialog->getSelectedTrainList();
    int count = qMin(train.size(), 50);
    for (int i = 0; i < count; i++) {
        QString s = train[i];
        prompt += s.remove('(') + _("、");
    }
    if (count < train.size()) {
        prompt += _("...(更多已隐藏)");
    }
    prompt.truncate(prompt.length() - 1);
    prompt += _("<br>");

    /*QLabel la;
    la.setText(prompt);
    QDialog dialog;
    QVBoxLayout vlayout;
    vlayout.addWidget(&la);
    dialog.setLayout(&vlayout);
    return dialog.exec();*/
    QMessageBox msg;
    msg.setTextFormat(Qt::RichText);
    QMessageBox::StandardButton clicked = msg.information(this, tr("确认信息"), prompt,
                                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    return clicked == QMessageBox::Yes;
}

void MainWindow::startOrStopGrabTicket()
{
    static bool grabTicketPbStatus;

    SessionData *sessionData = &NetHelper::instance()->sessionData();
    UserConfig &uc = AppConfig::instance().data().getUserConfig();

    if (!grabTicketPbStatus) {
        if (uc.staFromCode.isEmpty()) {
            formatOutput(_("请先填写出发站！"));
            return;
        }
        if (uc.staToName.isEmpty()) {
            formatOutput(_("请先填写到达站！"));
            return;
        }
        const QStringList &selectedPassengerList = passengerDialog->getSelectedPassenger();
        if (selectedPassengerList.isEmpty()) {
            formatOutput(_("请先选择乘车人！"));
            return;
        }
        const QStringList &selectedTrainList = trainNoDialog->getSelectedTrainList();
        if (selectedTrainList.isEmpty()) {
            formatOutput(_("请先选择车次！"));
            return;
        }
        const QStringList &selectedSeatTypeList = seatTypeDialog->getSelectedSeatType();
        if (selectedSeatTypeList.isEmpty()) {
            formatOutput(_("请先选择席别！"));
            return;
        }
        if (!promptBeforeStartGrab()) {
            return;
        }
        syncSelectedPassengerSnapshot();
        NetHelper::instance()->setCandidateSelectionSnapshot(
            seatTypeDialog->getSelectedSeatType(),
            trainNoDialog->getSelectedTrainSet());
    }
    sessionData->lastRunSuccess = false;
    grabTicketPbStatus = !grabTicketPbStatus;
    prepareGrabTicket(grabTicketPbStatus);
}

void MainWindow::doGrabTicket()
{
    static int enterTimes;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    if (sessionData->runStatus == EGRABTICKET) {
        if (settingDialog->isShortMode()) {
            grabTicketInterval = 3000;
        } else if (settingDialog->isRandomMode()) {
            std::uniform_int_distribution<int> dist(2000, 6000);
            grabTicketInterval = dist(*QRandomGenerator::global());
        } else if (settingDialog->isFixedTimeMode()) {
            enterTimes++;
            if (enterTimes >= 15) {
                settingDialog->setQueryTicketMode(ESHORTINTERVAL);
                enterTimes = 0;
            }
            grabTicketInterval = 1000;
        } else if (settingDialog->isCustomMode()) {
            grabTicketInterval = AppConfig::instance().data().grabSetting.grabIntervalSeconds > 0 ?
                AppConfig::instance().data().grabSetting.grabIntervalSeconds * 1000 : 1000;
        } else {
            grabTicketInterval = 3000;
        }

        doGrabTicketTimer->setInterval(grabTicketInterval);
        updateProgressBarTimer->setInterval(grabTicketInterval >> 3);
        nextRequestProgress->setRange(0, grabTicketInterval);
        nextRequestProgress->reset();
        queryTicket();
    }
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
    UserConfig &uc = AppConfig::instance().data().getUserConfig();
    uc.showTicketPrice = !uc.showTicketPrice;
    if (uc.showTicketPrice) {
        switchTicketShowTypePb->setText(tr("显示余票"));
    } else {
        switchTicketShowTypePb->setText(tr("显示票价"));
    }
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

void MainWindow::playMusic()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    QString musicFile = AppConfig::instance().data().generalSetting.customMusic && !AppConfig::instance().data().generalSetting.customMusicPath.isEmpty()?
                            AppConfig::instance().data().generalSetting.customMusicPath : AppConfig::instance().data().generalSetting.musicPath;
    if (player->source() != musicFile) {
        player->setSource(musicFile);
    }
    player->play();
}

void MainWindow::stopPlayMusic()
{
    if (player) {
        player->stop();
    }
}

void MainWindow::startOrStopPlayMusic()
{
    static bool playing;
    SessionData *sessionData = &NetHelper::instance()->sessionData();

    if (playing) {
        stopPlayMusic();
        playMusicPb->setText(tr("试听音乐"));
        if (stopMusicTimer->isActive()) {
            stopMusicTimer->stop();
        }
    } else {
        playMusic();
        playMusicPb->setText(tr("停止音乐"));
        if (AppConfig::instance().data().generalSetting.stopAfterTime &&
            !stopMusicTimer->isActive()) {
            stopMusicTimer->start(10 * 60 * 1000);
        }
    }
    playing = !playing;
}

void MainWindow::setMusicPath(const QString &path)
{
    if (player) {
        player->setSource(path);
    }
}

#ifdef HAS_CDN
void MainWindow::updateAvaliableCdnNum(int num)
{
    cdnIndicatorLabel->setText(_("CDN: %1 ").arg(num));
}

void MainWindow::getCdn()
{
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    if (AppConfig::instance().data().generalSetting.cdnEnable) {
        NetHelper::instance()->getCdn();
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
        trainNoDialog->addSelectedTrain(_("%1 (%2 %3").arg(item->text(), item1->text(), item2->text()));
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
        trainNoDialog->removeSelectedTrain(_("%1 (%2 %3").arg(item->text(), item1->text(), item2->text()));
    }
}

void MainWindow::rightMenuSelectTrainAll()
{
    trainNoDialog->addSelectedTrainAll();
}

void MainWindow::rightMenuUnselectTrainAll()
{
    trainNoDialog->clearSelectedTrain();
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
    QStandardItemModel *model = new QStandardItemModel;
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
    IconDelegate *iconDelegate = new IconDelegate(this);
    tableView->setItemDelegate(iconDelegate);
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
    static int lastStatus = -1;
    int status;
    QPixmap pixmap;

    if (ms != -1) {
        if (ms < 100) {
            status = 0;
            if (status != lastStatus) {
                lastStatus = status;
                pixmap.load(_(":/icon/images/perfect.png"));
                netQualityIndicateLabel->setPixmap(pixmap);
            }
            netQualityIndicateDescLabel->setText(_("%1ms 非常好").arg(ms));
        } else if (ms < 500) {
            status = 1;
            if (status != lastStatus) {
                pixmap.load(_(":/icon/images/good.png"));
                netQualityIndicateLabel->setPixmap(pixmap);
            }
            netQualityIndicateDescLabel->setText(_("%1ms 良好").arg(ms));
        } else if (ms < 1000) {
            status = 2;
            if (status != lastStatus) {
                pixmap.load(_(":/icon/images/good.png"));
                netQualityIndicateLabel->setPixmap(pixmap);
            }
            netQualityIndicateDescLabel->setText(_("%1ms 差").arg(ms));
        } else {
            if (ms < 2000) {
                status = 3;
                netQualityIndicateDescLabel->setText(_("%1ms 非常差").arg(ms));
            } else {
                status = 4;
                netQualityIndicateDescLabel->setText(_("%1ms 非常差").arg(ms));
            }
            if (status != lastStatus) {
                lastStatus = status;
                pixmap.load(_(":/icon/images/bad.png"));
                netQualityIndicateLabel->setPixmap(pixmap);

            }
        }
        updateLatencyChart(ms);
    } else {
        status = 5;
        if (status != lastStatus) {
            lastStatus = status;
            pixmap.load(_(":/icon/images/bad.png"));
            netQualityIndicateLabel->setPixmap(pixmap);
            netQualityIndicateDescLabel->setText(tr("中断"));
        }
    }
}

void MainWindow::readSettings()
{
    UserConfig &uc = AppConfig::instance().data().getUserConfig();
    QSettings setting;
    QString text = setting.value(_("query_ticket/from_station_name"), _("")).value<QString>();

    fromStationLe->setText(text);
    uc.staFromName = text;
    uc.staFromCode = NetHelper::instance()->sessionData().getStaCode()->value(text);

    text = setting.value(_("query_ticket/to_station_name"), _("")).value<QString>();
    uc.staToName = text;
    uc.staToCode = NetHelper::instance()->sessionData().getStaCode()->value(text);
    toStationLe->setText(text);

    text = setting.value(_("query_ticket/tour_date"), _("")).value<QString>();
    QDate curDate = QDate::currentDate();
    QDate setDate = QDate::fromString(text, _("yyyy-MM-dd"));

    if (!setDate.isValid() || setDate < curDate) {
        tourDateDe->setDate(curDate);
    } else {
        tourDateDe->setDate(setDate);
    }
    tourDateDe->setDateRange(curDate, curDate.addDays(14));
}

void MainWindow::initStatusBars()
{
    QPixmap pixmap;

#ifdef HAS_CDN
    cdnIndicatorLabel = new QLabel;
    cdnIndicatorLabel->setText(_("CDN: 0 "));
    statusBar()->addPermanentWidget(cdnIndicatorLabel);
#endif

    nextRequestProgress = new QProgressBar;
    nextRequestProgress->setMaximumSize(100, 20);
    statusBar()->addPermanentWidget(nextRequestProgress);

    netQualityIndicateLabel = new QLabel;
    pixmap.load(_(":/icon/images/perfect.png"));
    netQualityIndicateLabel->setPixmap(pixmap);
    statusBar()->addPermanentWidget(netQualityIndicateLabel);

    netQualityIndicateDescLabel = new QLabel;
    netQualityIndicateDescLabel->setText(_("非常好"));
    statusBar()->addPermanentWidget(netQualityIndicateDescLabel);

}

void MainWindow::showStatusBarMessage(const QString &message)
{
    statusBar()->showMessage(message);
}

void MainWindow::formatOutput(const QString &output)
{
    static QString textBuff;
    textBuff.clear();
    QDateTime date = QDateTime::currentDateTime();
    //textBuff += date.toString(Qt::ISODate);
    textBuff += date.toString(_("yyyy-MM-dd hh:mm:ss.zzz"));
    textBuff += QStringLiteral(" ") + output;
    browser->append(textBuff);
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    if (sessionData->runStatus == ESUBMITORDER ||
        sessionData->candidateRunStatus == ESUBMITCANDIDATE) {
        historyInfoBrower->append(textBuff);
    }
}

void MainWindow::formatWithColorOutput(const QString &output, const QColor color)
{
    static QString textBuff;
    textBuff.clear();
    QDateTime date = QDateTime::currentDateTime();
    textBuff += date.toString(Qt::ISODate);
    textBuff += QStringLiteral(" ") + output;
    browser->setTextColor(color);
    browser->append(textBuff);
    browser->setTextColor(QColor(0, 0, 0));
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
    delete tableView->itemDelegate();
    delete tableView;
    delete stopMusicTimer;
}
