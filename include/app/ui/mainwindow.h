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
#include <QProgressDialog>
#include "app/ui/dialog/settingdialog.h"
#include "app/ui/dialog/logindialog.h"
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
class SelectionModel;
class SelectionPanel;
class LogDock;
class StatusBarPanel;

namespace app {
class GrabController;
class MusicController;
class QueryPanel;
class TrainTableWidget;
class QueryPresenter;
}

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
    void updateTableView(QVector<QStringList> allTrain, QVariantMap stationMap);

protected:
    void resizeEvent(QResizeEvent *event);
    void closeEvent(QCloseEvent *event);

private slots:
    void about();
    void onlineHelp();
    void setUpTableView();
    void queryTicket();
    void addTrainToSelected(const QModelIndex &index);
    void rightMenuSelectTrain();
    void rightMenuSelectTrainAll();
    void rightMenuUnselectTrain();
    void rightMenuUnselectTrainAll();

public:
    void createUiComponent();
    void createDockWidget();
    void createRightMenu();
    void restoreQueryConditionUi();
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
    void queryTrainStopStation();
    void processStopStationReply(QVariantMap &data);
    void setStationNameCompleter(const QByteArray &nameText);
    bool hasStationNameCompleter();
    void updateNetQualityStatus(int ms);
    // 购票/候补流程是否正在跑（替代原先的 SessionData::runStatus 判断）。
    bool isTicketFlowBusy() const;
    void switchTableTicketShowType(bool showType);
    void switchTicketShowType();
    void resetLoginDialog();
    void showLoginDialog();
    void showMainWindow();
    void connectNetHelperEvents();
    // 对话框只发"我选了什么"的信号，文案与标签由主窗口合成：打断对话框→主窗口的反向依赖。
    void connectDialogSignals();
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
    QMenu *rightMenu;
    // 选择区（四个对话框、tips 标签、SelectionModel 与推送联动）统一由它持有。
    SelectionPanel *m_selection = nullptr;
    // 查询条件行：站名解析、条件写回配置、清空已选车次的联动都在面板内部。
    app::QueryPanel *m_query = nullptr;

public:
    LoginDialog *loginDialog;
    SettingDialog *settingDialog;
    SellTimeQueryDialog *selltimeDialog;

    QPushButton *grabTicketPb;
    QPushButton *playMusicPb;
    QVector<QString> queryStopStionArgs;

    BarChartView *statChart;
    LineChartView *delayChart;

    Ntp ntp;  // Ntp网络时间同步

    // 备注列（预订按钮）的绘制代理：单元格用样式画按钮，不再每行创建一个 QPushButton。
    ButtonDelegate *m_remarkDelegate = nullptr;
    app::TrainTableWidget *m_trains = nullptr;
    app::QueryPresenter *m_presenter = nullptr;

    // 单例只在构造时取一次，之后一律走成员：调用点短了，替换成注入时也只改这两行。
    NetHelper *m_net;
    LogDock *m_logDock = nullptr;
    StatusBarPanel *m_statusPanel = nullptr;
    app::GrabController *m_grab = nullptr;
    app::MusicController *m_music = nullptr;
    // 同一事件循环内多次选择变化合并成一次投递，避免逐条名单刷新刷出大量 post。
    // 会话快照：乘车人由网络层推送、车站目录由站点数据解析，UI 不再读 SessionData。
    QVector<PassengerInfo> m_passengers;
    StationDirectory m_stationDir;
    QSet<QString> m_frozenTrains;
    ConfigData *m_config;

    UpgradeManager upgradeMng;  // 版本更新处理器
    NotifyManager *notifyMng; // 消息通知管理器

    // 以下状态原先写在函数内的 static 变量里：跨实例共享、无法重置、单测不可控。
    QString lastStaFromCode;      // 上次生效的出发站电报码，用于判断是否清空已选车次
    QString lastStaToCode;        // 上次生效的到达站电报码
};

#endif // MAINWINDOW_H
