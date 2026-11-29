#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include "core/analysis/selection_context.h"
#include "core/domain/station_directory.h"
#include "core/domain/passenger.h"
#include <QTableView>
#include <QStandardItemModel>
#include <QDialog>
#include <QLabel>
#include <QDate>
#include <QtNetwork/QNetworkReply>
#include <QTextBrowser>
#include <QTableWidget>
#include <QMap>
#include <QStringList>
#include <QString>
#include <QProgressBar>
#include <QDateEdit>
#include <QMediaPlayer>
#include <QProgressDialog>
#include "app/ui/dialog/passengerdialog.h"
#include "app/ui/dialog/trainnodialog.h"
#include "app/ui/dialog/seattypedialog.h"
#include "app/ui/dialog/settingdialog.h"
#include "app/ui/dialog/logindialog.h"
#include "app/ui/dialog/seatdialog.h"
#include "chart/barchart.h"
#include "chart/linechart.h"
#include "lib/ntp/include/ntp.h"
#include "app/ui/dialog/selltimequerydialog.h"
#include "app/upgrademanager.h"
#include "app/ui/widget/completeedit.h"
#include "lib/qt-notify/notifymanager.h"

class AppConfig;
class ButtonDelegate;
class ConfigData;
class NetHelper;

namespace Ui {
class MainWindow;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(NetHelper *nh, QWidget *parent = nullptr);
    ~MainWindow();
    void setRemainTicketColor(QString &remain, QStandardItemModel *model, const QModelIndex &index, bool canCandidate);
    void setUp();

public slots:
    void userStartStationChanged();
    void userEndStationChanged();
    void userTourDateChanged(const QDate &date);
    void updateTableView(QVector<QStringList> allTrain, QVariantMap stationMap);

protected:
    void resizeEvent(QResizeEvent *event);
    void closeEvent(QCloseEvent *event);

private slots:
    void about();
    void onlineHelp();
    void setUpTableView();
    void queryTicket();
    void swapStation();
    void addTrainToSelected(const QModelIndex &index);
    void rightMenuSelectTrain();
    void rightMenuSelectTrainAll();
    void rightMenuUnselectTrain();
    void rightMenuUnselectTrainAll();

public:
    void createUiComponent();
    void initStatusBars();
    void createDockWidget();
    void createHistoryInfoDialog();
    void createRightMenu();
    void readSettings();
    void syncTime();
    void uamLogined();
    void uamNotLogined();
    void logout();
    void logoutSuccess();
    void showStatusBarMessage(const QString &message);
    void formatOutput(const QString &output);
    void commonSetting(QTabWidget *tab);
    void grabTicketSetting(QTabWidget *tab);
    void formatWithColorOutput(const QString &output, QColor color);
    bool canAddNewTrain(const QString &trainTime);
    void processQueryTicketReply(QVariantMap &data);
    void queryTrainStopStation();
    void processStopStationReply(QVariantMap &data);
    void setStationNameCompleter(const QByteArray &nameText);
    bool hasStationNameCompleter();
    void updateNetQualityStatus(int ms);
    void enterGrabTicketMode();
    void exitGrabTicketMode();
    void enterGrabMode();
    void exitGrabMode();
    void prepareGrabTicket(bool status);
    bool promptBeforeStartGrab();
    // 购票/候补流程是否正在跑（替代原先的 SessionData::runStatus 判断）。
    bool isTicketFlowBusy() const;
    void startOrStopGrabTicket();
    void doGrabTicket();
    void switchTableTicketShowType(bool showType);
    void switchTicketShowType();
    void resetLoginDialog();
    void showLoginDialog();
    void showMainWindow();
    void connectNetHelperEvents();
    void syncSelectedPassengerSnapshot();
    void playMusic();
    void stopPlayMusic();
    void startOrStopPlayMusic();
    void setMusicPath(const QString &path);
    void updateLoginButtonStatus(bool isLogin);
    void updateLatencyChart(int d);
    // 把当前界面上的选择结果与配置快照打包给 core 的选择算法。
    core::SelectionContext buildSelectionContext();
#ifdef HAS_CDN
    void updateAvaliableCdnNum(int num);
    void getCdn();
#endif
    // update
    void checkUpdateReply(const QVariantMap &varMap);
    void confirmUpdate();

private:
    Ui::MainWindow *ui;
    QTableView *tableView;
    QTextBrowser *browser;
    QTextBrowser *historyInfoBrower;
    QMenu *rightMenu;

public:
    LoginDialog *loginDialog;
    SettingDialog *settingDialog;
    PassengerDialog *passengerDialog;
    TrainNoDialog *trainNoDialog;
    SeatTypeDialog *seatTypeDialog;
    SeatDialog *seatDialog;
    QDialog *historyInfoDialog;
    SellTimeQueryDialog *selltimeDialog;
    QLabel *selectedPassengerTipsLabel;
    QLabel *selectedTrainTipsLabel;
    QLabel *selectedSeatTypeTipsLabel;
    QLabel *selectedSeatTipsLabel;
    QPushButton *loginButton;
#ifdef HAS_CDN
    QLabel *cdnIndicatorLabel;
#endif
    QLabel *netQualityIndicateLabel;
    QLabel *netQualityIndicateDescLabel;
    QProgressBar *nextRequestProgress;

    CompleteEdit *fromStationLe;
    CompleteEdit *toStationLe;
    QPushButton *swapStationPb;
    QPushButton *queryTicketPb;
    QPushButton *switchTicketShowTypePb;
    QDateEdit *tourDateDe;
    QPushButton *grabTicketPb;
    int grabTicketInterval;
    QTimer *doGrabTicketTimer;
    QTimer *fixedTimeGrabTimer;
    QTimer *updateProgressBarTimer;
    QVector<QString> queryStopStionArgs;

    QMediaPlayer *player;
    QPushButton *playMusicPb;
    QTimer *stopMusicTimer;

    QTimer *skipMaintenanceTimer;

    BarChartView *statChart;
    LineChartView *delayChart;
    LineChartView *latencyChart;

    Ntp ntp;  // Ntp网络时间同步

    // 备注列（预订按钮）的绘制代理：单元格用样式画按钮，不再每行创建一个 QPushButton。
    ButtonDelegate *m_remarkDelegate = nullptr;

    // 单例只在构造时取一次，之后一律走成员：调用点短了，替换成注入时也只改这两行。
    NetHelper *m_net;
    // 会话快照：乘车人由网络层推送、车站目录由站点数据解析，UI 不再读 SessionData。
    QVector<PassengerInfo> m_passengers;
    StationDirectory m_stationDir;
    QSet<QString> m_frozenTrains;
    ConfigData *m_config;

    UpgradeManager upgradeMng;  // 版本更新处理器
    NotifyManager *notifyMng; // 消息通知管理器
    bool reQueryMidOn;  // 是否需要重新查询中间车站，出发站/到达站/乘车日期 变化需要重新查询

    // 以下状态原先写在函数内的 static 变量里：跨实例共享、无法重置、单测不可控。
    QString lastStaFromCode;      // 上次生效的出发站电报码，用于判断是否清空已选车次
    QString lastStaToCode;        // 上次生效的到达站电报码
    bool grabTicketPbStatus = false;  // 抢票按钮当前是否处于“抢票中”
    int fixedModeEnterTimes = 0;  // 固定间隔模式下累计查询次数
    bool playingMusic = false;
    int lastNetQualityStatus = -1;  // 上次渲染的网络质量档位，避免重复加载图标
};

#endif // MAINWINDOW_H
