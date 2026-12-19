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
    // 自动刷新只发"该查了"的意图：由 queryTicket 统一判定忙态并决定是否发起，
    // 抢票轮询与手动查询共用一条路径，不在这里另开一条网络请求。
    m_autoRefreshTimer = new QTimer(this);
    m_autoRefreshTimer->setSingleShot(true);
    connect(m_autoRefreshTimer, &QTimer::timeout, this, [this]() {
        if (!isTicketFlowBusy() && (m_grab == nullptr || !m_grab->isActive())
            && m_query != nullptr && m_query->autoRefreshEnabled()) {
            queryTicket();
        }
        // 抢票/查询在途时跳过本轮但保持节拍，抢票结束后下一拍自动恢复。
        if (m_query != nullptr && m_query->autoRefreshEnabled()) {
            m_autoRefreshTimer->start();
            m_nextRefreshAt = QDateTime::currentDateTime().addSecs(m_query->autoRefreshSeconds());
        }
    });
    m_refreshHintTimer = new QTimer(this);
    m_refreshHintTimer->setInterval(1000);
    connect(m_refreshHintTimer, &QTimer::timeout, this, &MainWindow::updateRefreshHint);
    connect(m_query, &app::QueryPanel::autoRefreshChanged, this,
            [this](bool enabled, int seconds) {
                if (m_autoRefreshTimer == nullptr) {
                    return;
                }
                if (enabled && seconds > 0) {
                    m_autoRefreshTimer->start(seconds * 1000);
                    m_nextRefreshAt = QDateTime::currentDateTime().addSecs(seconds);
                    if (m_refreshHintTimer != nullptr) {
                        m_refreshHintTimer->start();
                    }
                    updateRefreshHint();
                } else {
                    m_autoRefreshTimer->stop();
                    if (m_refreshHintTimer != nullptr) {
                        m_refreshHintTimer->stop();
                    }
                    if (m_query != nullptr) {
                        m_query->setRefreshHint(tr("已关闭"));
                    }
                }
            });
    connect(m_query, &app::QueryPanel::selectionChanged, this, [this]() {
        // H4：换站/换日期由选择服务显式清空右侧选择、车次映射与可选集合，
        // 并广播 selectionChanged；对话框按快照重绘，不再依赖列表计数信号。
        if (m_selection != nullptr) {
            m_selection->clearForQueryChange();
        }
        // 表格与可选车次必须同源：选择模型清空后若表格还留着上一批车次，
        // 就会出现"表格有数据、未选中车次列表却是空的"这种错位。两边一起清。
        if (m_table != nullptr) {
            m_table->clearRows();
            m_table->setPlaceholder(tr("查询条件已变更，请重新查询"));
        }
        if (m_presenter != nullptr) {
            m_presenter->setRequeryMidStation(true);
        }
    });

    // 主行动按钮属于右侧“抢票清单”，不再混进查询条件行。
    playMusicPb = new QPushButton;
    playMusicPb->setText(tr("试听音乐"));
    playMusicPb->setToolTip(tr("试听抢票提示音"));
    grabTicketPb = new QPushButton;
    grabTicketPb->setText(tr("开始抢票"));
    grabTicketPb->setObjectName(QStringLiteral("primaryButton"));
    grabTicketPb->setMinimumHeight(38);
    grabTicketPb->setToolTip(tr("开始/停止抢票（Ctrl+Enter）"));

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

    // 查询结果分派器：解析/分析/提交草稿都在这里，窗口只接收“该渲染什么”。
    m_presenter = new app::QueryPresenter(m_executor, m_queryService, m_orderFlow, m_config,
                                         m_selection->selection(), m_logBus, this);

    // 查询轮次协议整体交给控制器：占位/代次/看门狗/cancel 都在它内部闭环。
    // A2：占位由控制器自己的原子量完成，GUI 不再直调 net 层对象；
    // 只保留 cancel（投递网络线程）与 presenter 代次登记两个窄回调。
    m_querySession.setCancel([this]() {
        m_executor->post([service = m_queryService]() { service->cancelTicketQuery(); });
    });
    m_querySession.setGenSink([this](quint64 generation) {
        if (m_presenter != nullptr) {
            m_presenter->setAnalysisGeneration(generation);
        }
    });
    // 看门狗到期 / 用户停止的代次与 cancel 已由控制器完成，窗口只落 UI 提示。
    connect(&m_querySession, &app::QuerySessionController::watchdogTimedOut,
            this, [this]() { finishQueryAsTimedOut(); });
    connect(&m_querySession, &app::QuerySessionController::roundStopped,
            this, [this]() { finishQueryAsStopped(); });

    // CDN 编排控制器：窗口只把组合根注入转交它，并把探测结果转发给设置页。
    m_cdnController = new app::CdnSettingsController(&m_configService, this);
    connect(m_cdnController, &app::CdnSettingsController::testFinished,
            this, [this](const QStringList &available, const QStringList &rejected) {
                if (settingDialog != nullptr) {
                    settingDialog->showCdnTestResult(available, rejected);
                }
            });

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
        // 清行（零结果等）时收起上一轮的筛选提示，避免旧提示残留。
        if (m_filterAppliedLabel != nullptr) {
            m_filterAppliedLabel->hide();
        }
    });
    connect(m_presenter, &app::QueryPresenter::rowsReady, this,
            [this](const core::TicketQueryResult &queryResult) {
                // 让出一次事件循环：先更新查询计数，再渲染整张表。
                // present() 返回本轮是否触发了筛选过滤，据此显示/隐藏常驻提示。
                QTimer::singleShot(0, m_table, [this, queryResult]() {
                    const bool filtered = m_table->present(queryResult);
                    if (m_filterAppliedLabel != nullptr) {
                        m_filterAppliedLabel->setVisible(filtered);
                    }
                });
                ++m_queryCount;
                if (m_resultSummary != nullptr) {
                    m_resultSummary->setText(
                        tr("更新于 %1 · 第 %2 次")
                            .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")))
                            .arg(m_queryCount));
                }
                // 清忙态/停看门狗不在这里做：交给唯一的 querySettled 终态处理器，
                // 这样零结果、下单成功丢弃等路径也能收口（评审 H4）。
            });
    // 唯一终态：有结果、零结果、下单成功后丢弃都会走到这里，统一清忙态。
    // 迟到回包（代次过期）在 presenter 里已被丢弃，不会提前解锁下一轮。
    connect(m_presenter, &app::QueryPresenter::querySettled, this, [this]() {
        // 正常终态：停看门狗，不推进代次（这一代的回包已被 presenter 接受）。
        m_querySession.settle();
        if (m_query != nullptr) {
            m_query->setQueryRetry(false);
            m_query->setQueryBusy(false);
            m_query->clearValidationError();
        }
        if (m_statusPanel != nullptr && (m_grab == nullptr || !m_grab->isActive())) {
            m_statusPanel->setFlowState(tr("空闲"));
        }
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

    // FlowView 把抢票确认/运行期错误转成结果区非模态条；版本信息等阻断性
    // 决策仍走它内部的模态框。
    connect(m_flowView, &app::FlowView::inlineConfirmationRequested,
            this, &MainWindow::showInlineConfirmation);
    connect(m_flowView, &app::FlowView::inlineErrorRequested,
            this, &MainWindow::showInlineError);

    m_upgrade = new UpgradeManager(m_executor, m_supportService, m_logBus, this);
    m_update = new app::UpdateFlow(m_upgrade, this);
    connect(m_update, &app::UpdateFlow::confirmationRequested,
            m_flowView, &app::FlowView::showConfirmation);
    connect(m_update, &app::UpdateFlow::errorOccurred,
            m_flowView, &app::FlowView::showError);
    // F32/R2-A2：状态面板必须先于任何捕获它的 lambda 构造。旧顺序里
    // m_session 的 loginStateChanged 回调捕获了尚未初始化的 m_statusPanel，
    // 登录状态在两者之间到达即为空指针解引用。
    m_statusPanel = new StatusBarPanel(statusBar(), this);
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
    connect(m_statusPanel, &StatusBarPanel::loginRequested, m_session, &app::SessionFlow::showLogin);
    connect(m_statusPanel, &StatusBarPanel::logoutRequested, m_session, &app::SessionFlow::logout);

    // R2-H3：NotificationService 必须先于 createDockWidget() 构造——后者会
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

    createDockWidget();
    createCentralWidget();
    // 先把上次的窗口/分栏/列显示恢复好，再建菜单：菜单的勾选状态据此初始化。
    resize(QSize(1200, 800));
    restoreUiState();
    createUiComponent();

    m_music = new app::MusicController(m_config, this);
    connect(m_music, &app::MusicController::playingChanged, this, [this](bool playing) {
        playMusicPb->setText(playing ? tr("停止音乐") : tr("试听音乐"));
    });
    connect(playMusicPb, &QPushButton::clicked, m_music, &app::MusicController::toggle);

    // 抢票状态机与界面解耦：控制器只发信号，按钮文案/面板禁用/进度条都在这里接线。
    m_grab = new app::GrabController(m_executor, m_orderFlow, m_config,
                                     m_selection->selection(), m_logBus, this);
    m_grab->setShowPriceProvider([this]() { return m_showTicketPrice; });
    // P1-1：抢票停止时统一走 QuerySessionController 的轮次失效（推进代次+cancel），
    // 与「停止查询」入口共用同一套协议，杜绝两个语义分叉的停止所有者。
    m_grab->setRoundStopper([this]() { m_querySession.stopRound(); });
    // 主行动按钮的三种文案与颜色：开始（主色）/ 抢票中（危险色）/ 等待起售（危险色，可取消）。
    const auto applyGrabButton = [this](bool pending) {
        const bool active = (m_grab != nullptr && m_grab->isActive());
        grabTicketPb->setText(pending ? tr("等待起售（可取消）")
                                     : (active ? tr("停止抢票") : tr("开始抢票")));
        const QString role = (pending || active) ? QStringLiteral("dangerButton")
                                                 : QStringLiteral("primaryButton");
        if (grabTicketPb->objectName() != role) {
            grabTicketPb->setObjectName(role);
            grabTicketPb->style()->unpolish(grabTicketPb);
            grabTicketPb->style()->polish(grabTicketPb);
        }
    };
    connect(grabTicketPb, &QPushButton::clicked, m_grab, &app::GrabController::toggle);
    connect(m_grab, &app::GrabController::confirmationRequested,
            m_flowView, &app::FlowView::showConfirmation);
    connect(m_selection->selection(), &SelectionModel::passengersChanged,
            this, [this]() { m_selection->clearFieldErrors(); });
    connect(m_selection->selection(), &SelectionModel::trainsChanged,
            this, [this]() { m_selection->clearFieldErrors(); });
    connect(m_selection->selection(), &SelectionModel::seatTypesChanged,
            this, [this]() { m_selection->clearFieldErrors(); });
    connect(m_grab, &app::GrabController::grabStateChanged, this, [this, applyGrabButton](bool active) {
        applyGrabButton(false);
        m_query->setFlowBusy(active);
        m_table->setFlowActive(active);
        m_statusPanel->setFlowState(active ? tr("抢票中") : tr("空闲"));
        m_statusPanel->setProgressVisible(active);
        if (active) {
            // 新一轮抢票：次数与计时从头开始，横幅持续可见。
            m_grabRounds = 0;
            m_grabElapsed.restart();
            if (m_grabBannerTimer != nullptr) {
                m_grabBannerTimer->start();
            }
            updateGrabBanner();
        } else if (m_grabBannerTimer != nullptr) {
            m_grabBannerTimer->stop();
            if (m_grabBanner != nullptr) {
                m_grabBanner->hide();
            }
        }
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
    connect(m_grab, &app::GrabController::pendingStateChanged, this,
            [this, applyGrabButton](bool pending) {
        applyGrabButton(pending);
        if (pending) {
            m_statusPanel->setFlowState(tr("等待起售"));
            m_grabElapsed.restart();
            if (m_grabBannerTimer != nullptr) {
                m_grabBannerTimer->start();
            }
            updateGrabBanner();
        } else {
            // N83：定时抢票取消（pending→false 但未进入抓票）后，1Hz 横幅定时器
            // 此前没人停，会一直空转。这里统一收口：非活跃态停表并隐藏横幅。
            if (m_grabBannerTimer != nullptr) {
                m_grabBannerTimer->stop();
            }
            if (m_grabBanner != nullptr) {
                m_grabBanner->hide();
            }
        }
    });
    connect(m_grab, &app::GrabController::validationFailed, this,
            [this](const QString &field, const QString &message) {
        showToast({message, core::FeedbackSeverity::Error, false});
        // 缺项来自右侧清单时，先展开被折叠/窄窗口隐藏的清单再聚焦对应行。
        if (field == QLatin1String("passenger") || field == QLatin1String("train")
            || field == QLatin1String("seat")) {
            if (m_listToggle != nullptr && !m_listToggle->isChecked()) {
                m_listToggle->setChecked(true);
            }
            m_selection->focusField(field);
        } else if (field == QLatin1String("from")) {
            m_query->showValidationError(message, nullptr);
            m_query->focusFromStation();
        } else if (field == QLatin1String("to")) {
            m_query->showValidationError(message, nullptr);
        }
    });
    connect(m_grab, &app::GrabController::queryDue, this, [this]() {
        ++m_grabRounds;
        queryTicket();
    });
    connect(m_grab, &app::GrabController::switchPriceDisplayRequested, this, [this]() {
        switchTicketShowType();
    });
    connect(m_grab, &app::GrabController::progressMaximumChanged, this,
            [this](int maximum) {
        m_grabIntervalMs = maximum;
        if (m_statusPanel != nullptr) {
            m_statusPanel->setProgressMaximum(maximum);
        }
    });
    connect(m_grab, &app::GrabController::progressResetRequested,
            m_statusPanel, &StatusBarPanel::resetProgress);
    connect(m_grab, &app::GrabController::progressStepRequested,
            m_statusPanel, &StatusBarPanel::advanceProgress);

    // 通知投递不挂在对话框上；AppController 把网络事实翻译成上述幂等动作。
    // m_notifications 已在 createDockWidget() 之前构造（R2-H3）。
    m_appController = new app::AppController(
        m_loginService, m_queryService, m_orderFlow, m_supportService,
        m_grab, m_music, m_notifications, m_config, m_executor, this);
    // N33：终态失败原因的三个落点——toast 即时提示、日志留痕、状态栏驻留。
    // AppController 只翻译事实，具体展示在这里完成，避免它反向依赖 MainWindow。
    connect(m_appController, &app::AppController::flowFailed, this,
            [this](const core::FeedbackMessage &feedback) {
                showToast(feedback);
                statusBar()->showMessage(feedback.text, 15000);
                m_logBus->post(feedback.text);
            });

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
    connect(m_queryService, &IQueryService::queryFailed, this,
            [this](quint64 generation, const core::FeedbackMessage &feedback) {
                // F10：只有当前活跃轮的失败事实才能结算；旧轮迟到失败不得停掉
                // 新轮看门狗、清掉新轮忙态或弹出属于上一轮的提示。
                if (!m_querySession.settle(generation)) {
                    return;
                }
                // 严重程度由发送方给出，不再靠中文关键字猜测。
                const bool isError = feedback.severity == core::FeedbackSeverity::Error;
                // 收到本轮网络侧事实即停看门狗；代次不变（结果去向由 presenter 决定）。
                if (m_query != nullptr) {
                    m_query->setQueryRetry(isError || feedback.retryable);
                    m_query->setQueryBusy(false);
                }
                if (isError) {
                    // 保留上一次的查询结果，只在摘要标出本次失败，避免白表。
                    if (m_resultSummary != nullptr) {
                        m_resultSummary->setText(
                            tr("更新失败 %1")
                                .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss"))));
                    }
                    if (m_statusPanel != nullptr && (m_grab == nullptr || !m_grab->isActive())) {
                        m_statusPanel->setFlowState(tr("查询失败"));
                    }
                    showInlineError(tr("查询失败"), feedback.text);
                }
                showToast(feedback);
                m_logBus->post(feedback.text);
            },
            Qt::QueuedConnection);
    // M2：乘车人提示与查询轮无关，只展示，绝不能 settle() 或清忙态——
    // 否则查询在途时一条无关提示会停掉看门狗，回包丢失后抢票轮次静默卡死。
    connect(m_queryService, &IQueryService::passengerNotice, this,
            [this](const core::FeedbackMessage &feedback) {
                showToast(feedback);
                m_logBus->post(feedback.text);
            },
            Qt::QueuedConnection);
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
    // 乘车人完整资料不再在界面镜像：由 QueryTicket 在分析前从网络侧 sessionData
    // 按值填入 SelectionContext。界面只经 passengerListsUpdated 展示"选了谁"。
    // 载荷是结构化 Passenger，界面按身份值搬移，不再按展示串猜人。
    connect(m_queryService, &IQueryService::passengerListsUpdated, this,
            [this](const QList<core::Passenger> &selected, const QList<core::Passenger> &unselected) {
        m_selection->passengerDialog()->clearPassenger();
        for (const core::Passenger &passenger : selected) {
            m_selection->passengerDialog()->addSelectedPassenger(passenger);
        }
        for (const core::Passenger &passenger : unselected) {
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
    // R2-L6/PAY-H1：支付结局必须用户可见。旧实现支付失败只写 LogDock（默认
    // 隐藏），用户点"支付未支付订单"后界面毫无反应。这里把结局送到状态栏并
    // 自动展开日志栏，category 非空（失败）时额外提示。
    connect(m_payService, &IPayService::paymentFinished, this,
            [this](core::payflow::PayFlowState, const QString &category, const QString &detail) {
                const QString text = category.isEmpty()
                                         ? detail
                                         : QStringLiteral("[%1] %2").arg(category, detail);
                if (!text.isEmpty()) {
                    statusBar()->showMessage(text, 15000);
                    formatOutput(text);
                    if (m_logDockWidget != nullptr && !m_logDockWidget->isVisible()) {
                        m_logDockWidget->setVisible(true);
                    }
                }
            }, Qt::QueuedConnection);
    // B10：net 只给事实值与原始链接；标题、正文（含 HTML）、图标都在这里决定。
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
    connect(settingDialog, &SettingDialog::cdnTestRequested,
            m_cdnController, &app::CdnSettingsController::testNodes);
}

void MainWindow::updateLatencyChart(int d)
{
    m_logDock->updateLatency(d);
}

void MainWindow::createDockWidget()
{
    m_logDockWidget = new QDockWidget(tr("运行日志"), this);
    m_logDockWidget->setObjectName(QStringLiteral("logDock"));
    // 只设一次：Movable | Closable。旧代码连调两次 setFeatures，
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
    QHBoxLayout *topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(12, 8, 12, 8);
    topLayout->setSpacing(8);

    QLabel *brand = new QLabel(tr("云映 12306"));
    brand->setObjectName(QStringLiteral("appTitle"));
    topLayout->addWidget(brand);
    topLayout->addStretch();

    m_listToggle = new QToolButton;
    m_listToggle->setText(tr("清单"));
    m_listToggle->setCheckable(true);
    m_listToggle->setChecked(true);
    m_listToggle->setToolTip(tr("显示/隐藏右侧抢票清单"));
    m_listToggle->setAccessibleName(tr("显示或隐藏抢票清单"));
    connect(m_listToggle, &QToolButton::toggled, this, [this](bool visible) {
        // 用户主动切换才算偏好；窄窗口自动折叠不改偏好。
        m_listUserVisible = visible;
        if (m_listPanel != nullptr) {
            m_listPanel->setVisible(visible);
        }
    });
    topLayout->addWidget(m_listToggle);

    m_statusPanel->loginButton()->setToolTip(tr("登录/注销 12306 账号"));
    topLayout->addWidget(m_statusPanel->loginButton());

    QPushButton *settingsPb = new QPushButton(tr("设置"));
    settingsPb->setToolTip(tr("打开设置"));
    connect(settingsPb, &QPushButton::clicked, settingDialog, &SettingDialog::show);
    topLayout->addWidget(settingsPb);

    QToolButton *moreBtn = new QToolButton;
    moreBtn->setText(tr("更多"));
    moreBtn->setPopupMode(QToolButton::InstantPopup);
    moreBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    QMenu *moreMenu = new QMenu(moreBtn);
    moreMenu->addAction(tr("起售查询"), selltimeDialog, &SellTimeQueryDialog::show);
    moreMenu->addAction(tr("历史提交"), m_logDock, &LogDock::showHistoryDialog);
    moreMenu->addAction(tr("异常统计"), statChart, &BarChartView::show);
    moreMenu->addAction(tr("时延统计"), delayChart, &LineChartView::show);
    moreMenu->addSeparator();
    moreMenu->addAction(tr("在线帮助"), this, &MainWindow::onlineHelp);
    moreBtn->setMenu(moreMenu);
    topLayout->addWidget(moreBtn);

    // 查询条：出发站 ⇄ 到达站 · 日期 · 查询 · 显示票价 · 起售查询。
    QWidget *queryBar = new QWidget;
    queryBar->setObjectName(QStringLiteral("queryBar"));
    QHBoxLayout *queryLayout = new QHBoxLayout(queryBar);
    queryLayout->setContentsMargins(12, 6, 12, 6);
    queryLayout->setSpacing(0);
    queryLayout->addWidget(m_query->widget());

    QPushButton *sellTimePb = new QPushButton(tr("起售查询"));
    sellTimePb->setToolTip(tr("查询各车站的起售时间"));
    sellTimePb->setAccessibleName(tr("起售查询"));
    connect(sellTimePb, &QPushButton::clicked, selltimeDialog, &SellTimeQueryDialog::show);
    m_query->appendWidget(sellTimePb);

    // 主体：左侧结果表格，右侧“抢票清单”。主行动紧挨前置条件。
    m_splitter = new QSplitter(Qt::Horizontal);
    m_splitter->setObjectName(QStringLiteral("mainSplitter"));
    m_splitter->setChildrenCollapsible(false);

    QWidget *resultPanel = new QWidget;
    QVBoxLayout *resultLayout = new QVBoxLayout(resultPanel);
    resultLayout->setContentsMargins(8, 8, 4, 0);
    resultLayout->setSpacing(6);
    QHBoxLayout *resultHeader = new QHBoxLayout;
    resultHeader->setSpacing(8);
    QLabel *resultTitle = new QLabel(tr("余票结果"));
    resultTitle->setObjectName(QStringLiteral("panelTitle"));
    m_resultSummary = new QLabel(tr("尚未查询"));
    m_resultSummary->setObjectName(QStringLiteral("resultSummary"));
    QPushButton *refreshPb = new QPushButton(tr("刷新"));
    refreshPb->setObjectName(QStringLiteral("linkButton"));
    refreshPb->setToolTip(tr("立即刷新余票（F5）"));
    refreshPb->setAccessibleName(tr("刷新余票"));
    connect(refreshPb, &QPushButton::clicked, this, &MainWindow::queryTicket);
    resultHeader->addWidget(resultTitle);
    resultHeader->addWidget(m_resultSummary);
    resultHeader->addStretch();
    resultHeader->addWidget(refreshPb);
    resultLayout->addLayout(resultHeader);

    // 非模态确认/错误条：抢票确认默认焦点在"取消"，运行期错误可关闭并跳日志。
    // 与 toast 不同，它常驻结果区直到用户处理，不依赖 4 秒计时。
    m_inlinePrompt = new QWidget;
    m_inlinePrompt->setObjectName(QStringLiteral("inlinePrompt"));
    QHBoxLayout *inlineLayout = new QHBoxLayout(m_inlinePrompt);
    inlineLayout->setContentsMargins(10, 6, 10, 6);
    inlineLayout->setSpacing(8);
    m_inlinePromptLabel = new QLabel;
    m_inlinePromptLabel->setObjectName(QStringLiteral("inlinePromptLabel"));
    m_inlinePromptLabel->setWordWrap(true);
    inlineLayout->addWidget(m_inlinePromptLabel, 1);
    m_inlineCancelPb = new QPushButton(tr("取消"));
    m_inlineAcceptPb = new QPushButton(tr("开始抢票"));
    m_inlineAcceptPb->setObjectName(QStringLiteral("primaryButton"));
    inlineLayout->addWidget(m_inlineCancelPb);
    inlineLayout->addWidget(m_inlineAcceptPb);
    m_inlinePrompt->hide();
    resultLayout->addWidget(m_inlinePrompt);
    connect(m_inlineAcceptPb, &QPushButton::clicked, this, [this]() {
        if (m_inlineIsError) {
            if (m_logDock != nullptr) {
                m_logDock->focusErrorLogs();
            }
            if (m_logDockWidget != nullptr) {
                m_logDockWidget->show();
                m_logDockWidget->raise();
            }
            hideInlinePrompt();
            return;
        }
        const FlowConfirmation cb = std::move(m_pendingConfirmation);
        m_pendingConfirmation = nullptr;
        hideInlinePrompt();
        if (cb) {
            cb(true);
        }
    });
    connect(m_inlineCancelPb, &QPushButton::clicked, this, [this]() {
        if (m_inlineIsError) {
            hideInlinePrompt();
            return;
        }
        const FlowConfirmation cb = std::move(m_pendingConfirmation);
        m_pendingConfirmation = nullptr;
        hideInlinePrompt();
        if (cb) {
            cb(false);
        }
    });

    m_grabBanner = new QLabel;
    m_grabBanner->setObjectName(QStringLiteral("grabBanner"));
    m_grabBanner->setWordWrap(true);
    m_grabBanner->hide();
    resultLayout->addWidget(m_grabBanner);
    m_grabBannerTimer = new QTimer(this);
    m_grabBannerTimer->setInterval(1000);
    connect(m_grabBannerTimer, &QTimer::timeout, this, &MainWindow::updateGrabBanner);

    resultLayout->addWidget(m_table->viewHost(), 1);

    // 结果被筛选条件过滤掉车次时常驻提示，提醒"看到的不是全部车次"。
    // 放在表格之后（resultLayout 末尾），由 present() 的返回值驱动显隐。
    m_filterAppliedLabel = new QLabel(tr("筛选条件已应用"));
    m_filterAppliedLabel->setObjectName(QStringLiteral("filterAppliedLabel"));
    m_filterAppliedLabel->setAlignment(Qt::AlignCenter);
    m_filterAppliedLabel->hide();
    resultLayout->addWidget(m_filterAppliedLabel);

    m_splitter->addWidget(resultPanel);

    m_listPanel = new QWidget;
    m_listPanel->setObjectName(QStringLiteral("listPanel"));
    m_listPanel->setMinimumWidth(250);
    m_listPanel->setMaximumWidth(380);
    QVBoxLayout *listLayout = new QVBoxLayout(m_listPanel);
    listLayout->setContentsMargins(12, 10, 12, 12);
    listLayout->setSpacing(10);

    QLabel *listTitle = new QLabel(tr("抢票清单"));
    listTitle->setObjectName(QStringLiteral("panelTitle"));
    listLayout->addWidget(listTitle);
    listLayout->addWidget(m_selection->widget());
    listLayout->addStretch(1);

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
    m_splitter->setSizes({900, 320});

    QVBoxLayout *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(topBar);
    root->addWidget(queryBar);
    root->addWidget(m_splitter, 1);
    setCentralWidget(central);

    // 轻提示挂在中央区，浮在内容上方；不拦截鼠标，几秒后自动隐藏。
    m_toast = new QLabel(central);
    m_toast->setObjectName(QStringLiteral("toast"));
    m_toast->setAlignment(Qt::AlignCenter);
    m_toast->setWordWrap(true);
    // 需要接收"重试/查看日志"链接点击，不能再对鼠标透明。
    m_toast->setOpenExternalLinks(false);
    m_toast->hide();
    m_toastTimer = new QTimer(this);
    m_toastTimer->setSingleShot(true);
    m_toastTimer->setInterval(4000);
    connect(m_toastTimer, &QTimer::timeout, this, [this]() {
        m_toast->hide();
        if (!m_toastQueue.isEmpty()) {
            const core::FeedbackMessage next = m_toastQueue.takeFirst();
            QTimer::singleShot(0, this, [this, next]() { showToastNow(next); });
        }
    });
    // 可重试的 toast 带一个内联"重试"链接；Error 则给"查看日志"。
    connect(m_toast, &QLabel::linkActivated, this, [this](const QString &link) {
        if (link == QStringLiteral("retry")) {
            m_toastTimer->stop();
            m_toast->hide();
            queryTicket();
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

void MainWindow::restoreUiState()
{
    // F30：UI 状态键统一注册，读写都经 ConfigService；键名与旧 QSettings
    // group/key 完全一致，老配置无需迁移。
    const QByteArray geometry = m_configService.value(core::kMainWindowGeometry).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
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
        // 用户上次主动折叠过则由 saveUiState() 写入的 false 尊重其偏好。
        m_logDockWidget->setVisible(
            m_configService.value(core::kMainWindowLogVisible, true).toBool());
    }
    if (m_listToggle != nullptr && m_configService.contains(core::kMainWindowListVisible)) {
        const bool visible = m_configService.value(core::kMainWindowListVisible).toBool();
        m_listUserVisible = visible;
        m_listToggle->setChecked(visible);
    }
    if (m_query != nullptr) {
        m_query->setAutoRefresh(m_configService.value(core::kMainWindowAutoRefresh).toBool(),
                                m_configService.value(core::kMainWindowAutoRefreshSeconds).toInt());
    }
}

void MainWindow::saveUiState()
{
    // F30：与 restoreUiState 共用同一份注册键，写入也只经 ConfigService。
    m_configService.setValue(core::kMainWindowGeometry, saveGeometry());
    if (m_splitter != nullptr) {
        m_configService.setValue(core::kMainWindowSplitter, m_splitter->saveState());
    }
    if (m_table != nullptr) {
        m_configService.setValue(core::kMainWindowDetailColumns, m_table->isDetailMode());
        m_configService.setValue(core::kMainWindowTableHeader, m_table->saveHeaderState());
    }
    if (m_logDockWidget != nullptr) {
        m_configService.setValue(core::kMainWindowLogVisible, m_logDockWidget->isVisible());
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

    action = new QAction(tr("&查询"), this);
    action->setShortcut(QKeySequence(Qt::Key_F5));
    action->setStatusTip(tr("按当前条件查询余票（F5）"));
    connect(action, &QAction::triggered, this, &MainWindow::queryTicket);
    menu->addAction(action);

    action = new QAction(tr("开始/停止抢票"), this);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    action->setStatusTip(tr("开始或停止抢票（Ctrl+Enter）"));
    connect(action, &QAction::triggered, this, [this]() {
        if (m_grab != nullptr) {
            m_grab->toggle();
        }
    });
    menu->addAction(action);

    action = new QAction(tr("聚焦出发站"), this);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F));
    action->setStatusTip(tr("把焦点移到出发站输入框（Ctrl+F）"));
    connect(action, &QAction::triggered, m_query, &app::QueryPanel::focusFromStation);
    menu->addAction(action);

    menu->addSeparator();

    action = new QAction(tr("&立即同步时间"), this);
    action->setStatusTip(tr("立即从指定的时间服务器同步时间"));
    connect(action, &QAction::triggered, this, &MainWindow::manualSyncTime);
    menu->addAction(action);

    // M1：不再用 connect 的 context object（m_payService）隐式把 lambda
    // 投递到网络线程——那会绕过 NetworkExecutor 的关闭闩锁与 beforePostHook。
    // 统一显式走 post()，调用点一眼可见"命令去了网络线程"。
    action = new QAction(tr("&支付未支付的订单"), this);
    action->setStatusTip(tr("支付未支付的订单"));
    connect(action, &QAction::triggered, this, [this]() {
        if (m_executor != nullptr && m_payService != nullptr) {
            m_executor->post([pay = m_payService]() { pay->queryNoCompleteOrder(); });
        }
    });
    menu->addAction(action);

    action = new QAction(tr("&支付未支付的候补订单"), this);
    action->setStatusTip(tr("支付未支付的候补订单"));
    connect(action, &QAction::triggered, this, [this]() {
        if (m_executor != nullptr && m_payService != nullptr) {
            m_executor->post([pay = m_payService]() { pay->cqueryQueue(); });
        }
    });
    menu->addAction(action);

    menu = menuBar()->addMenu(tr("&显示"));

    action = new QAction(tr("运行日志"), this);
    action->setCheckable(true);
    action->setChecked(m_logDockWidget != nullptr && m_logDockWidget->isVisible());
    connect(action, &QAction::toggled, this, [this](bool visible) {
        if (m_logDockWidget != nullptr) {
            m_logDockWidget->setVisible(visible);
        }
    });
    connect(m_logDockWidget, &QDockWidget::visibilityChanged, action, &QAction::setChecked);
    menu->addAction(action);

    action = new QAction(tr("显示全部席别列"), this);
    action->setCheckable(true);
    action->setChecked(m_table != nullptr && m_table->isDetailMode());
    connect(action, &QAction::toggled, m_table, &app::TrainTableController::setDetailMode);
    menu->addAction(action);

    menu->addSeparator();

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
    // 新一轮查询（或校验失败）先收起上一轮的筛选提示，等本轮结果回来再决定。
    if (m_filterAppliedLabel != nullptr) {
        m_filterAppliedLabel->hide();
    }

    if (uc.staFromCode.isEmpty()) {
        m_query->showValidationError(tr("请先填写出发站"));
        m_query->focusFromStation();
        if (m_table != nullptr) {
            m_table->setQueryError(tr("请先填写出发站"));
        }
        formatOutput(_("请先填写出发站！"));
        return;
    }
    if (uc.staToName.isEmpty()) {
        m_query->showValidationError(tr("请先填写到达站"));
        if (m_table != nullptr) {
            m_table->setQueryError(tr("请先填写到达站"));
        }
        formatOutput(_("请先填写到达站！"));
        return;
    }
    m_query->clearValidationError();

    if (!uc.staFromCode.isEmpty() && !uc.staToCode.isEmpty()) {
        // 单飞占位 / 代次推进 / 看门狗启表都由 QuerySessionController 在 beginRound
        // 内按序完成：先同步 claim 成功才推进代次，否则被丢弃的请求会把在途结果
        // "作废"（活锁）。isTicketFlowBusy 属订单流程，仍由窗口先挡一道。
        const quint64 generation = isTicketFlowBusy() ? 0 : m_querySession.beginRound();
        if (generation != 0) {
            // 发起查询时就把这一轮要用的选择/配置冻结成值：回包线程直接用它分析，
            // 不会在半路回读界面控件，也不需要 GUI 事后再通知一次。
            // P1-2：只有真正进入 Grabbing 才按抓票语义分析/下单。
            // Pending 期间手动查询（含 F5）按普通余票查询处理，
            // 排队期绝不能因 canBooking>0 在预定时刻前下单。
            const bool grabbing = (m_grab != nullptr && m_grab->isGrabbing());
            // A1：冻结请求的全部输入交给纯函数构建；窗口只保留控件读取与 UI 副作用。
            const auto input = app::buildQueryRequest(
                *m_config, buildSelectionContext(), generation, grabbing,
                m_appController->candidateSucceeded());
            if (!grabbing && m_statusPanel != nullptr) {
                m_statusPanel->setFlowState(tr("查询中"));
            }
            if (!grabbing && m_resultSummary != nullptr) {
                m_resultSummary->setText(tr("查询中…"));
            }

            // 查询态：条件区禁用并显示“查询中…”，结果区清空并显示占位；
            // 抢票中每一轮自动查询不闪表，沿用上一轮结果。
            m_query->setQueryBusy(true);
            if (!grabbing && m_table != nullptr) {
                m_table->setQueryPending();
            }

            // 代次登记已由控制器的 genSink 在 beginRound 内完成（更早发出的
            // 回包即使晚到也不会触发动作）；看门狗也在其中启动。
            m_executor->post([query = m_queryService, input]() { query->queryTicket(input); });
        }
    } else {
        formatOutput(_("出发站或到达站的站点识别码为空！"));
    }
}

void MainWindow::updateRefreshHint()
{
    if (m_query == nullptr || !m_query->autoRefreshEnabled()) {
        return;
    }
    if (m_grab != nullptr && m_grab->isActive()) {
        m_query->setRefreshHint(tr("抢票中暂停"));
    } else if (m_querySession.roundActive()) {
        // A2：在途状态读 app 侧轮次控制器，不再直调 net 对象的查询方法。
        m_query->setRefreshHint(tr("查询中延后"));
    } else {
        const int remaining = qMax(0, QDateTime::currentDateTime().secsTo(m_nextRefreshAt));
        m_query->setRefreshHint(tr("%1s 后刷新").arg(remaining));
    }
}

void MainWindow::finishQueryAsTimedOut()
{
    // 网络层在预期时间内没给出任何事实：界面解除忙态。
    // 推进代次、登记代次、投递 cancel 已由控制器的看门狗在 emit 前完成；
    // 不调用 setQueryError，保留上一轮结果。
    if (m_query != nullptr) {
        m_query->setQueryRetry(true);
        m_query->setQueryBusy(false);
    }
    if (m_statusPanel != nullptr && (m_grab == nullptr || !m_grab->isActive())) {
        m_statusPanel->setFlowState(tr("查询超时"));
    }
    if (m_resultSummary != nullptr) {
        m_resultSummary->setText(tr("查询超时，点击重试"));
    }
    showToast({tr("查询超时，点击重试"), core::FeedbackSeverity::Error, true});
}

void MainWindow::stopQuery()
{
    // 协议收口（停表 / 代次 / cancel）交给控制器；它 emit roundStopped 后
    // 由 finishQueryAsStopped 落界面。保持幂等：无在途轮次时 stopRound 仍安全。
    m_querySession.stopRound();
}

void MainWindow::finishQueryAsStopped()
{
    if (m_query != nullptr) {
        m_query->setQueryRetry(true);
        m_query->setQueryBusy(false);
    }
    if (m_statusPanel != nullptr && (m_grab == nullptr || !m_grab->isActive())) {
        m_statusPanel->setFlowState(tr("空闲"));
    }
    if (m_resultSummary != nullptr) {
        m_resultSummary->setText(tr("查询已停止，点击重试"));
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

    // 窄窗口优先保证结果表格可读：临时折叠清单，但不改用户偏好。
    // 用 1100px 作为阈值：低于它时两栏会把表格压到不可用。
    constexpr int kCompactWidth = 1100;
    // 查询行同步收纳：窄窗口保住车站输入与查询按钮，扩展项进"更多"菜单。
    if (m_query != nullptr) {
        m_query->setCompact(width() < kCompactWidth);
    }
    if (width() < kCompactWidth && !m_listAutoCollapsed) {
        m_listAutoCollapsed = true;
        if (m_listPanel != nullptr && m_listPanel->isVisible()) {
            m_listPanel->hide();
        }
        if (m_listToggle != nullptr && m_listToggle->isChecked()) {
            const QSignalBlocker blocker(m_listToggle);
            m_listToggle->setChecked(false);
        }
    } else if (width() >= kCompactWidth && m_listAutoCollapsed) {
        m_listAutoCollapsed = false;
        const bool restore = m_listUserVisible;
        if (m_listToggle != nullptr) {
            const QSignalBlocker blocker(m_listToggle);
            m_listToggle->setChecked(restore);
        }
        if (m_listPanel != nullptr) {
            m_listPanel->setVisible(restore);
        }
    }

    if (m_toast != nullptr && m_toast->isVisible() && centralWidget() != nullptr) {
        const QWidget *host = centralWidget();
        m_toast->move(qMax(8, (host->width() - m_toast->width()) / 2),
                      qMax(8, host->height() - m_toast->height() - 24));
    }
}

void MainWindow::showToast(const core::FeedbackMessage &message)
{
    if (m_toast == nullptr || message.text.isEmpty()) {
        return;
    }
    if (m_toastTimer != nullptr && m_toastTimer->isActive()) {
        // 正在显示：排队；超过 3 条后合并，避免连续消息互相覆盖。
        if (m_toastQueue.size() >= 2) {
            const int pending = m_toastQueue.size() + 1;
            m_toastQueue.clear();
            m_toastQueue.append({tr("%1 条新消息").arg(pending), core::FeedbackSeverity::Info,
                                 false});
        } else {
            m_toastQueue.append(message);
        }
        return;
    }
    showToastNow(message);
}

void MainWindow::showToastNow(const core::FeedbackMessage &message)
{
    m_currentToast = message;
    const bool isError = message.severity == core::FeedbackSeverity::Error;
    m_toast->setProperty("error", isError);
    // 可重试的提示带内联动作；纯 Info 不打扰用户点链接。
    if (message.retryable || isError) {
        const QString action = message.retryable ? QStringLiteral("retry") : QStringLiteral("log");
        const QString label = message.retryable ? tr("重试") : tr("查看日志");
        m_toast->setTextFormat(Qt::RichText);
        m_toast->setText(tr("%1 <a href='%2' style='text-decoration:none;color:inherit'>[%3]</a>")
                             .arg(message.text.toHtmlEscaped(), action, label));
    } else {
        m_toast->setTextFormat(Qt::PlainText);
        m_toast->setText(message.text);
    }
    m_toast->style()->unpolish(m_toast);
    m_toast->style()->polish(m_toast);
    m_toast->adjustSize();
    m_toast->setMaximumWidth(qMax(240, width() - 80));
    m_toast->adjustSize();
    const QWidget *host = centralWidget();
    if (host != nullptr) {
        m_toast->move(qMax(8, (host->width() - m_toast->width()) / 2),
                      qMax(8, host->height() - m_toast->height() - 24));
    }
    m_toast->raise();
    m_toast->show();
    if (m_toastTimer != nullptr) {
        m_toastTimer->start();
    }
}

void MainWindow::showInlineConfirmation(const QString &title, const QString &question,
                                        FlowPromptStyle style,
                                        const FlowConfirmation &onYes)
{
    if (m_inlinePrompt == nullptr) {
        if (onYes) {
            onYes(false);
        }
        return;
    }
    m_inlineIsError = false;
    m_pendingConfirmation = onYes;
    m_inlinePromptLabel->setTextFormat(Qt::RichText);
    m_inlinePromptLabel->setText(tr("<b>%1</b><br>%2").arg(title.toHtmlEscaped(), question));
    m_inlineAcceptPb->setText(style == FlowPromptStyle::Question ? tr("开始抢票") : tr("确定"));
    m_inlineAcceptPb->setAccessibleName(m_inlineAcceptPb->text());
    m_inlineCancelPb->setText(tr("取消"));
    m_inlineCancelPb->setAccessibleName(tr("取消抢票"));
    m_inlinePrompt->show();
    // 有副作用的操作：默认焦点放在"取消"，避免顺手回车就启动抢票。
    m_inlineCancelPb->setFocus();
}

void MainWindow::showInlineError(const QString &title, const QString &message)
{
    // P1-4：确认条被错误提示覆盖时，必须以 cb(false) 结算挂起的确认，
    // 否则 GrabController 的确认标志永不复位，「开始抢票」本次运行永久失效。
    if (m_pendingConfirmation) {
        const FlowConfirmation cb = std::move(m_pendingConfirmation);
        m_pendingConfirmation = nullptr;
        cb(false);
    }
    if (m_grab != nullptr) {
        m_grab->rejectPendingConfirmation();
    }
    if (m_inlinePrompt == nullptr) {
        return;
    }
    m_inlineIsError = true;
    m_inlinePromptLabel->setTextFormat(Qt::RichText);
    m_inlinePromptLabel->setText(
        tr("<b>%1</b><br>%2").arg(title.toHtmlEscaped(), message.toHtmlEscaped()));
    m_inlineAcceptPb->setText(tr("查看日志"));
    m_inlineAcceptPb->setAccessibleName(tr("查看日志"));
    m_inlineCancelPb->setText(tr("关闭"));
    m_inlineCancelPb->setAccessibleName(tr("关闭提示"));
    m_inlinePrompt->show();
}

void MainWindow::hideInlinePrompt()
{
    // P1-4：隐藏确认条同样要结算挂起回调（幂等：确认条自己的取消按钮已先置空）。
    if (m_pendingConfirmation) {
        const FlowConfirmation cb = std::move(m_pendingConfirmation);
        m_pendingConfirmation = nullptr;
        cb(false);
    }
    if (m_grab != nullptr) {
        m_grab->rejectPendingConfirmation();
    }
    m_inlineIsError = false;
    if (m_inlinePrompt != nullptr) {
        m_inlinePrompt->hide();
    }
}

void MainWindow::updateGrabBanner()
{
    if (m_grabBanner == nullptr || m_grab == nullptr) {
        return;
    }
    if (!m_grab->isActive()) {
        m_grabBanner->hide();
        return;
    }
    // N83：单调时钟毫秒差，跨午夜不会翻负；qMax 兜底防御任何异常回拨。
    const int elapsed = qMax(0, static_cast<int>(m_grabElapsed.elapsed() / 1000));
    const QString runtime = QStringLiteral("%1:%2:%3")
                                .arg(elapsed / 3600, 2, 10, QLatin1Char('0'))
                                .arg((elapsed / 60) % 60, 2, 10, QLatin1Char('0'))
                                .arg(elapsed % 60, 2, 10, QLatin1Char('0'));
    if (m_grab->isPending()) {
        m_grabBanner->setText(tr("等待起售（可取消） · 已等待 %1").arg(runtime));
    } else {
        const int period = qMax(1, m_grabIntervalMs / 1000);
        const int next = period - (elapsed % period);
        m_grabBanner->setText(tr("抢票中 · 第 %1 次 · 下次 %2s · 已运行 %3")
                                  .arg(m_grabRounds)
                                  .arg(next)
                                  .arg(runtime));
    }
    m_grabBanner->show();
    m_grabBanner->raise();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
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
    // 冻结车次不在这里填：它是网络线程独占的权威状态，由 QueryTicket 在
    // 回包分析前从 FrozenTrain 取一份值快照填入 SelectionContext。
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

void MainWindow::setAnonymousQueryBootstrapApplier(std::function<void()> applier)
{
    m_anonymousQueryBootstrapApplier = std::move(applier);
}

void MainWindow::setCdnConfigApplier(std::function<void(bool, int, QString)> applier)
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

MainWindow::~MainWindow()
{
    // A4/T1：在窗口仍存活时先清掉网络侧在途探测回调。转发给控制器（它是本窗口
    // 子对象，先于 delete stack 析构）；控制器析构里也会再调一次，幂等。
    if (m_cdnController != nullptr) {
        m_cdnController->cancelTest();
    }
    delete ui;
}
