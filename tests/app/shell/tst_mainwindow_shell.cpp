#include <QtTest>

#include <QApplication>
#include <QAction>
#include <QDockWidget>
#include <QBarCategoryAxis>
#include <QToolButton>
#include <QMenu>
#include <QImage>
#include <QHBoxLayout>
#include <QFile>
#include <QFont>
#include <QComboBox>
#include <QChartView>
#include <QChart>
#include <QCalendarWidget>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QWidget>

#include "app/charts/barchart.h"
#include "app/views/dialogs/frozentraindialog.h"
#include "app/presentation/traintablecontroller.h"
#include "app/shell/mainwindow.h"
#include "app/shell/mainwindow_parts.h"
#include "app/shell/networkfacade.h"
#include "app/services/layout_metrics.h"
#include "core/config/configdata.h"
#include "core/domain/station_directory.h"
#include "core/log/log_bus.h"
#include "net/login/loginclient.h"
#include "net/networkstack.h"
#include "app/shell/result_noticecenter.h"
#include "app/views/dialogs/selltimequerydialog.h"
#include "app/views/dialogs/logindialog.h"
#include "app/views/dialogs/filterdialog.h"
#include "app/views/dialogs/settingdialog.h"
#include "app/views/dialogs/settings/candidatesettingspage.h"
#include "app/views/dialogs/settings/generalsettingspage.h"
#include "app/views/dialogs/settings/notifysettingspage.h"
#include "app/views/dialogs/settings/cdnsettingspage.h"
#include "app/presentation/analysismessages.h"
#include <QFormLayout>
#include <QGridLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QGroupBox>
#include <QCheckBox>
#include <QDateEdit>
#include "app/services/notificationservice.h"
#include <QAbstractButton>
#include <QMessageBox>
#include <QTabWidget>
#include "app/views/flowview.h"
#include "app/views/widgets/logdock.h"
#include "app/views/widgets/statusbarpanel.h"
#include "app/views/widgets/querypanel.h"
#include "app/views/traintablecolumn.h"
#include "app/flows/flow_signals.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/config_store.h"
#include "core/config/configdata.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_fields.h"
#include "core/log/log_bus.h"
#include "core/payflow/payflow.h"
#include "core/protocol/ticketqueryresult.h"
#include "net/common/netmetrics.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/isupportservice.h"
#include "net/transport/networkexecutor.h"

#include "../fakes.h"

namespace {
// 不触网的 ISupportService / IPayService 替身：MainWindow 构造与析构只需要
// 非空接口对象用于信号连接，测试不触发任何网络动作。
class FakeSupportService : public ISupportService
{
public:
    void checkUpdate() override {}
    void downloadFile(const QString &, quint64) override {}
    void cancelDownload() override {}
    void sendWxNotify(const QString &, const QString &, quint64) override {}
    void queryWxNotifyStatus(const QString &, const QString &, quint64) override {}
    void sendWebhook(const QString &, const QByteArray &, quint64) override {}
};

class FakePayService : public IPayService
{
public:
    int queryNoCompleteOrderCalls = 0;
    int cqueryQueueCalls = 0;
    void queryNoCompleteOrder() override { ++queryNoCompleteOrderCalls; }
    void cqueryQueue() override { ++cqueryQueueCalls; }
    void warmPublicIp() override {}
    void payAfterOrderSucceeded() override {}
    void payAfterCandidateSucceeded() override {}
    void setSubmitToken(const QString &) override {}
    core::payflow::PayFlowState payState() const override { return core::payflow::PayIdle; }
};

QAction *findActionByShortcut(QObject *root, const QKeySequence &seq)
{
    if (root == nullptr) {
        return nullptr;
    }
    // QMenu::addAction 不改 action 父对象（此处父对象是 MainWindow），从 window 根递归查。
    const QList<QAction *> all = root->findChildren<QAction *>();
    for (QAction *a : all) {
        if (a->shortcut() == seq) {
            return a;
        }
    }
    return nullptr;
}

class BusyOrderFlowService : public FakeOrderFlowService
{
public:
    bool busyFlag = false;
    bool isBusy() const override { return busyFlag; }
};

StationDirectory shellStationDirectory()
{
    StationDirectory directory;
    directory.codeByName.insert(QStringLiteral("北京"), QStringLiteral("VAP"));
    directory.codeByName.insert(QStringLiteral("上海"), QStringLiteral("SHH"));
    directory.entries.append({QByteArrayLiteral("北京"), QByteArrayLiteral("VAP"),
                              QByteArrayLiteral("beijing"), QByteArrayLiteral("bj")});
    directory.entries.append({QByteArrayLiteral("上海"), QByteArrayLiteral("SHH"),
                              QByteArrayLiteral("shanghai"), QByteArrayLiteral("sh")});
    return directory;
}

void configureStations(ConfigData &config)
{
    config.userConfig.staFromName = QStringLiteral("北京");
    config.userConfig.staToName = QStringLiteral("上海");
    config.setStationCodes(QStringLiteral("VAP"), QStringLiteral("SHH"));
}

QStringList shellRawTrain(const QString &code, const QString &startTime)
{
    QStringList train;
    train.resize(int(ETRAININFOMAX));
    train[ESECRETSTR] = QStringLiteral("secret-") + code;
    train[ETRAINNO] = QStringLiteral("train-no-") + code;
    train[ESTATIONTRAINCODE] = code;
    train[ESTARTSTATIONTELECODE] = QStringLiteral("BJP");
    train[EENDSTATIONTELECODE] = QStringLiteral("SHH");
    train[EFROMSTATIONTELECODE] = QStringLiteral("BJP");
    train[ETOSTATIONTELECODE] = QStringLiteral("SHH");
    train[ESTARTTIME] = startTime;
    train[EARRIVETIME] = QStringLiteral("12:00");
    train[ESPENDTIME] = QStringLiteral("04:00");
    train[ECANWEBBUY] = QStringLiteral("Y");
    train[EDWFLAG] = QStringLiteral("5#0#0#0#0#0");
    for (int field = int(EGGNUM); field < int(EYPEX); ++field) {
        train[field] = QStringLiteral("*");
    }
    train[EZENUM] = QStringLiteral("有");
    return train;
}

bool hasButtonWithText(QObject *root, const QString &text)
{
    if (root == nullptr) {
        return false;
    }
    for (QPushButton *b : root->findChildren<QPushButton *>()) {
        if (b->text() == text) {
            return true;
        }
    }
    return false;
}

void clickModalButtonByTextLater(const QString &text)
{
    QTimer::singleShot(0, [text]() {
        QWidget *modal = QApplication::activeModalWidget();
        if (modal == nullptr) {
            return;
        }
        for (QPushButton *b : modal->findChildren<QPushButton *>()) {
            if (b->text() == text) {
                b->click();
                return;
            }
        }
    });
}
} // namespace

class ShellSmokeTest : public QObject
{
    Q_OBJECT

private slots:
    void constructRestoresClampedGeometryAndShellContracts();
    void toastPositionsAtHostBottomCenterOnFirstShowAndQueue();
    void filterEntrySitsBeforeRefreshAndOpensFilterDialog();
    void refreshLinkBusyShowsToastAndHasLargerHitArea();
    void toastPaymentRetryLinkUsesPaymentAction();
    void sessionExpiredReportsSessionLossAndRestoresLoginButton();
    void versionDialogEscCloseAndEnterAllSettleFalse();
    void validationFailureKeepsNonEmptyResultTableRows();
    void historyDialogClearsOnlyAfterConfirmAndBatchLoads();
    void barChartShortLabelsMinimumSizeAndFullSummary();
    void frozenTrainMenuOpensDialogAndReceivesSnapshots();
    void logFilterOverlayMainClearConfirmAndHistoryExport();
    void moreButtonsAndCalendarIndicatorRenderArrows();
    void logBusLevelDrivesOnlyErrorFilter();
    void settingDialogEscPersistsGeometryAndLastTab();
    void paymentFailureAndAboutUseUserFacingText();
    void candidatePageLabelsHintsAndDuplicateRule();
    void settingsPagesGridAndRightAlignedFormLayouts();
    void paymentFailureUserTextChineseMapping();
    // 清单开关保持勾选并提示窄窗折叠（按钮仍留在清单面板内）； 菜单与刷新提示。
    void compactRefreshHintAndToolMenu();
    // 运行日志等宽不折行、错误行着色、搜索 ExtraSelection 高亮。
    void logDockMonospaceNoWrapErrorColorAndSearchHighlight();
    void logDockEnlargedHeightWhenOpenedAfterHiddenStart();
    // 日志显隐偏好只随显式用户动作改变并即时落盘，不被瞬时隐藏（最小化/拖动）覆盖。
    void logDockPreferenceOnlyChangesOnExplicitUserActions();
    // 状态栏账号、流程状态 tone、CDN 摘要与高 DPI 图标。
    void statusBarAccountToneCdnInfoAndDpiIcon();
    // 出票通知投递失败在成功横幅可见并直达设置。
    void deliveryResultFailureShowsInTicketedBanner();
    // 候补与抢票成功横幅均不展示乘车人姓名。
    void ticketedBannerOmitsPassengers();
    // 设置页统一命名。
    void settingsPagesUseUnifiedNamingAndAuthCodeToggle();
    // 菜单与横幅共用支付查询忙态与超时。
    void payMenuAndBannerShareBusyState();
    // 自动唤起路径（不经 launchPayQuery、轮号为 0）的支付页不得被吞。
    void autoPayPageReadyNotSwallowedWithoutManualRound();
    // 柱状图 Y 水平网格与最大值定标。
    void barChartGridAndMaxCap();
    // 界面侧网络门面按值投递、判活并转发信号。
    void networkFacadePostsAndForwardsSignals();
    // 真实网络实现自身无 signals，转发器必须遍历接口方法区间。
    void networkFacadeForwardsRealImplSignals();
    // 1200 宽默认窗口下恢复上次展开的抢票清单，不得误判为窄窗折叠。
    void listPanelStaysExpandedAtDefaultWidth();
    // UI 通知栈、设置自动保存/恢复默认、起售结构化结果。
    void noticeCenterPrioritizesAndExpires();
    void confirmationBarSurvivesNoticeCenterRefresh();
    void confirmationBarLongContentFitsWithoutClipping();
    void settingDialogAutoSaveFeedbackAndRestoreDefaults();
    void clearConfigMenuStopsWritingUiPreferencesOnExit();
    void sellTimeDialogShowsStructuredSortableTable();
};

void ShellSmokeTest::constructRestoresClampedGeometryAndShellContracts()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;

    // 预置一份来自超大/多显示器的越界几何：restoreUiState 必须经 clampToScreen 收敛。
    QWidget geometrySource;
    geometrySource.resize(6000, 6000);
    geometrySource.move(12000, 9000);
    configService.setValue(core::kMainWindowGeometry, geometrySource.saveGeometry());
    configService.setValue(core::kMainWindowLogVisible, true);

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    {
        MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                          &query, &orderFlow, &config, configService, nullptr);
        QVERIFY(window.menuBar() != nullptr);
        QVERIFY(window.statusBar() != nullptr);
        QVERIFY(!window.windowTitle().isEmpty());
        QCOMPARE(window.objectName(), QStringLiteral("MainWindow"));

        QScreen *screen = QGuiApplication::primaryScreen();
        QVERIFY(screen != nullptr);
        const QRect avail = screen->availableGeometry();
        const QRect geo = window.frameGeometry();
        QVERIFY2(geo.width() <= qMax(320, avail.width()) + 8,
                 qPrintable(QStringLiteral("width=%1 avail=%2").arg(geo.width()).arg(avail.width())));
        QVERIFY(geo.height() <= qMax(240, avail.height()) + 8);
        QVERIFY(geo.center().x() >= avail.left() - 40 && geo.center().x() <= avail.right() + 40);

        // 直接调用公开的 clampToScreen：人为移到屏幕外后也必须拉回可用工作区。
        window.resize(4000, 4000);
        window.move(avail.right() + 5000, avail.bottom() + 5000);
        window.clampToScreen();
        const QRect clamped = window.frameGeometry();
        QVERIFY(clamped.width() <= qMax(320, avail.width()) + 8);
        QVERIFY(clamped.height() <= qMax(240, avail.height()) + 8);
        QVERIFY(clamped.left() >= avail.left() - 8 || clamped.center().x() >= avail.left());
        QVERIFY(clamped.top() >= avail.top() - 8);

        // 关键壳层 objectName / 控件契约。
        QDockWidget *logDock = window.findChild<QDockWidget *>(QStringLiteral("logDock"));
        QVERIFY(logDock != nullptr);
        QPushButton *grabButton = nullptr;
        for (QPushButton *b : window.findChildren<QPushButton *>()) {
            if (b->text() == QStringLiteral("开始抢票") || b->text().contains(QStringLiteral("抢票"))) {
                grabButton = b;
                if (b->objectName() == QLatin1String("primaryButton")) {
                    break;
                }
            }
        }
        QVERIFY(grabButton != nullptr);
        bool hasAccessibleEditButton = false;
        for (QPushButton *b : window.findChildren<QPushButton *>()) {
            if (b->accessibleName() == QStringLiteral("编辑乘车人")) {
                hasAccessibleEditButton = true;
                break;
            }
        }
        QVERIFY(hasAccessibleEditButton);

        // 菜单与快捷键：Ctrl+F 聚焦出发站、 查询、Ctrl+Enter 抢票。
        QAction *focusFrom = findActionByShortcut(&window, QKeySequence(Qt::CTRL | Qt::Key_F));
        QVERIFY(focusFrom != nullptr);
        QVERIFY(focusFrom->text().contains(QStringLiteral("聚焦出发站")));
        QVERIFY(findActionByShortcut(&window, QKeySequence(Qt::Key_F5)) != nullptr);
        QVERIFY(findActionByShortcut(&window, QKeySequence(Qt::CTRL | Qt::Key_Return)) != nullptr);

        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(logDock->isVisible(), 3000);
        if (avail.height() >= 1000) {
            QVERIFY2(logDock->height() >= 250 && logDock->height() <= 305,
                     qPrintable(QStringLiteral("winH=%1 dockH=%2").arg(window.height()).arg(logDock->height())));
        }
        QVERIFY2(logDock->height() > 256,
                 qPrintable(QStringLiteral("logDock height=%1 window height=%2")
                                .arg(logDock->height()).arg(window.height())));
        window.activateWindow();
        focusFrom->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(window.focusWidget() != nullptr, 3000);
        QVERIFY(qobject_cast<QLineEdit *>(window.focusWidget()) != nullptr);
        window.hide();

        // 持久化偏好不被瞬时状态覆盖，关闭落盘正常完成。
        window.saveUiState();
        QVERIFY(configService.value(core::kMainWindowGeometry).toByteArray().size() > 0);
        window.close();
        window.hide();
    }
}

void ShellSmokeTest::toastPositionsAtHostBottomCenterOnFirstShowAndQueue()
{
    QWidget host;
    host.resize(900, 620);
    QLabel label(&host);
    label.setObjectName(QStringLiteral("toast"));
    label.setWordWrap(true);
    label.hide();
    // QLabel::isVisible() 要求祖先宿主也可见；offscreen 下同样先显示宿主。
    host.show();
    QCOMPARE(label.pos(), QPoint(0, 0)); // 默认未布局位置正是回归前首弹落点

    app::ToastPresenter presenter(&label, &host);
    const auto expectedPos = [&]() {
        return QPoint(qMax(8, (host.width() - label.width()) / 2),
                      qMax(8, host.height() - label.height() - 24));
    };

    // 首次弹出（隐藏态调用 showNow）：必须直接落在宿主底部居中而非 (0,0) 左上角。
    presenter.show(core::FeedbackMessage{QStringLiteral("查询失败：网络超时，请稍后重试"),
                                         core::FeedbackSeverity::Error, false});
    QVERIFY(label.isVisible());
    // 通知横幅有最小横幅宽度，不再随短文案缩成小药丸；同时不超出宿主留白上限。
    QVERIFY2(label.width() >= app::ui::kToastMinWidth,
             qPrintable(QStringLiteral("toast 宽度过窄: %1").arg(label.width())));
    QVERIFY(label.width() <= host.width() - app::ui::kToastHostGutter);
    QCOMPARE(label.pos(), expectedPos());
    QVERIFY(label.y() > host.height() / 2);
    QVERIFY(label.y() + label.height() <= host.height());

    // 窄窗 + 长文案换行：relocate 后仍在宿主底部且水平居中。
    host.resize(420, 480);
    presenter.relocate();
    QVERIFY(label.width() >= qMin(app::ui::kToastMinWidth,
                                  host.width() - app::ui::kToastHostGutter));
    QVERIFY(label.width() <= host.width() - app::ui::kToastHostGutter);
    QCOMPARE(label.pos(), expectedPos());
    QVERIFY(label.x() >= 8);
    QVERIFY(label.y() > host.height() / 2);
    QVERIFY(label.y() + label.height() <= host.height());

    // 队列切换路径（onTimeout 先 hide 再单拍 showNow）：同样不能落回 (0,0)。
    presenter.show(core::FeedbackMessage{QStringLiteral("第二条排队提示"), core::FeedbackSeverity::Info, false});
    QMetaObject::invokeMethod(&presenter, "onTimeout", Qt::DirectConnection);
    QTRY_VERIFY_WITH_TIMEOUT(label.isVisible(), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(label.pos(), expectedPos(), 3000);
    QVERIFY(label.pos() != QPoint(0, 0));
    QVERIFY(label.y() > host.height() / 2);
    host.hide();
}

void ShellSmokeTest::filterEntrySitsBeforeRefreshAndOpensFilterDialog()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    configService.setValue(core::kMainWindowGeometry, QByteArray());

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.show();

    QPushButton *filterPb = nullptr;
    QPushButton *refreshPb = nullptr;
    for (QPushButton *b : window.findChildren<QPushButton *>(QStringLiteral("linkButton"))) {
        if (b->text() == QStringLiteral("查看 · 修改筛选")) {
            filterPb = b;
        } else if (b->text() == QStringLiteral("刷新")) {
            refreshPb = b;
        }
    }
    QVERIFY(filterPb != nullptr);
    QVERIFY(refreshPb != nullptr);
    QCOMPARE(filterPb->objectName(), QStringLiteral("linkButton"));
    QVERIFY(filterPb->minimumWidth() >= 50);
    QVERIFY(filterPb->minimumHeight() >= 26);
    QVERIFY(filterPb->cursor().shape() == Qt::PointingHandCursor);

    // 入口与刷新按钮位于结果区同一标题行布局，且在刷新按钮之前。
    QWidget *resultPanel = window.findChild<QWidget *>(QStringLiteral("resultPanel"));
    QVERIFY(resultPanel != nullptr);
    QLayout *headerLayout = nullptr;
    for (QLayout *layout : resultPanel->findChildren<QLayout *>()) {
        if (layout->indexOf(filterPb) >= 0 && layout->indexOf(refreshPb) >= 0) {
            headerLayout = layout;
            break;
        }
    }
    QVERIFY(headerLayout != nullptr);
    QVERIFY(headerLayout->indexOf(filterPb) < headerLayout->indexOf(refreshPb));

    // 点击入口打开独立筛选对话框，一般设置页不再承载筛选分组。
    FilterDialog *dialog = window.findChild<FilterDialog *>();
    QVERIFY(dialog != nullptr);
    QVERIFY(dialog->findChild<QCheckBox *>(QStringLiteral("trainTypeAllCb")) != nullptr);
    QVERIFY(dialog->findChild<QLayout *>(QStringLiteral("trainTypeFlowLayout")) != nullptr);
    filterPb->click();
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isVisible(), 3000);
    dialog->hide();
    window.hide();
}

void ShellSmokeTest::refreshLinkBusyShowsToastAndHasLargerHitArea()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    configService.setValue(core::kMainWindowGeometry, QByteArray());
    configureStations(config);

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    BusyOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.setStationNameCompleter(shellStationDirectory());
    window.show();

    QPushButton *refreshPb = nullptr;
    for (QPushButton *b : window.findChildren<QPushButton *>(QStringLiteral("linkButton"))) {
        if (b->text() == QStringLiteral("刷新")) {
            refreshPb = b;
            break;
        }
    }
    QVERIFY(refreshPb != nullptr);
    QVERIFY(refreshPb->minimumWidth() >= 50);
    QVERIFY(refreshPb->minimumHeight() >= 26);

    QLabel *toast = window.findChild<QLabel *>(QStringLiteral("toast"));
    QVERIFY(toast != nullptr);

    // 闲态点击刷新：发起正常查询（FakeQueryService 不回包，保持 roundActive=true），无忙态提示。
    refreshPb->click();
    QVERIFY(!toast->text().contains(QStringLiteral("进行中，请稍候")));

    // 第二轮：上一轮查询在途 -> 手动刷新撞上 generation==0，给可见 Toast 提示。
    refreshPb->click();
    QVERIFY(!toast->isHidden());
    QVERIFY(toast->text().contains(QStringLiteral("进行中")) || toast->text().contains(QStringLiteral("繁忙")));

    window.hide();
}

void ShellSmokeTest::toastPaymentRetryLinkUsesPaymentAction()
{
    // 先直接验证 ToastPresenter 对 RetryPaymentPage 生成专用 href。
    QWidget host;
    host.resize(700, 500);
    QLabel toastLabel(&host);
    host.show();
    app::ToastPresenter presenter(&toastLabel, &host);
    presenter.show(core::FeedbackMessage{QStringLiteral("打开支付页面失败"),
                                         core::FeedbackSeverity::Error, true,
                                         core::ToastAction::RetryPaymentPage});
    QVERIFY(toastLabel.text().contains(QStringLiteral("retry-payment")));
    host.hide();

    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    configService.setValue(core::kMainWindowGeometry, QByteArray());

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    QLabel *toast = window.findChild<QLabel *>(QStringLiteral("toast"));
    QVERIFY(toast != nullptr);
    // 点击 Toast 的“重试（支付页）”链接应重新请求支付页而非余票查询。
    emit toast->linkActivated(QStringLiteral("retry-payment"));
    QCOMPARE(pay.queryNoCompleteOrderCalls, 1);
    QCOMPARE(pay.cqueryQueueCalls, 0);
}

void ShellSmokeTest::sessionExpiredReportsSessionLossAndRestoresLoginButton()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    configService.setValue(core::kMainWindowGeometry, QByteArray());

    // 用独立网络线程承载 executor，真实验证 logoutSucceeded 发出后
    // stopTicketFlows/reportSessionLost 被投递到网络线程执行（同线程 executor
    // 与无线程断言的 fake 会掩盖这类回归）。
    QThread netThread;
    net::NetworkExecutor *executor = new net::NetworkExecutor;
    executor->moveToThread(&netThread);
    netThread.start();
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakePassengerService passenger;
    FakeOrderFlowService orderFlow;

    MainWindow window(executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr,
                      nullptr, nullptr, &passenger);
    window.show();

    // 生产启动时 SessionFlow::setUp() 会先初始化登录弹窗控件；这里补齐同样的前置步骤。
    LoginDialog *loginDialog = window.findChild<LoginDialog *>();
    QVERIFY(loginDialog != nullptr);
    loginDialog->setUp();

    // 模拟已登录成功：SessionFlow 切登录按钮为“注销”。
    emit login.loginSucceeded();
    QTRY_VERIFY_WITH_TIMEOUT(hasButtonWithText(&window, QStringLiteral("注销")), 3000);

    // 乘车人查询发现 sessionExpired -> AppController 停抓票并向网络线程投递 reportSessionLost。
    emit passenger.sessionExpired();
    QTRY_COMPARE_WITH_TIMEOUT(login.sessionLostCalls, 1, 3000);
    // 断言 reportSessionLost 确实在网络线程执行，而非 GUI 线程。
    QCOMPARE(login.lastSessionLostThread, static_cast<QThread *>(&netThread));

    // LoginClient::reportSessionLost 随后发出 loginStateLost -> 界面切回“登录”而非停在“注销”。
    emit login.loginStateLost();
    QTRY_VERIFY_WITH_TIMEOUT(!hasButtonWithText(&window, QStringLiteral("注销"))
                             && hasButtonWithText(&window, QStringLiteral("登录")), 3000);

    window.hide();
    executor->markShutdown();
    QMetaObject::invokeMethod(executor, &QObject::deleteLater, Qt::BlockingQueuedConnection);
    netThread.quit();
    netThread.wait();
}

void ShellSmokeTest::versionDialogEscCloseAndEnterAllSettleFalse()
{
    ConfigData config;
    core::ConfigService service;
    net::NetworkExecutor executor;
    FakeLoginService login;
    QWidget host;
    host.resize(640, 480);
    host.show();

    app::FlowView flow(&executor, &login, &config, service, &host);

    // 1. Esc 取消
    bool called = false;
    bool yes = true;
    QTimer::singleShot(0, []() {
        if (QWidget *m = QApplication::activeModalWidget()) {
            QTest::keyClick(m, Qt::Key_Escape);
        }
    });
    flow.showConfirmation(QStringLiteral("版本更新"), QStringLiteral("是否升级？"),
                          FlowPromptStyle::VersionInfo,
                          [&called, &yes](bool v) { called = true; yes = v; });
    QVERIFY(called);
    QVERIFY(!yes);

    // 2. X 关闭（QDialog::close 等价）
    called = false;
    yes = true;
    QTimer::singleShot(0, []() {
        if (QWidget *m = QApplication::activeModalWidget()) {
            m->close();
        }
    });
    flow.showConfirmation(QStringLiteral("版本更新"), QStringLiteral("是否升级？"),
                          FlowPromptStyle::VersionInfo,
                          [&called, &yes](bool v) { called = true; yes = v; });
    QVERIFY(called);
    QVERIFY(!yes);

    // 3. Enter 默认落在“否”上
    called = false;
    yes = true;
    QTimer::singleShot(0, []() {
        if (QWidget *m = QApplication::activeModalWidget()) {
            bool sawDefaultNo = false;
            for (QPushButton *b : m->findChildren<QPushButton *>()) {
                if (b->text() == QStringLiteral("否") && b->isDefault()) {
                    sawDefaultNo = true;
                }
            }
            QVERIFY(sawDefaultNo);
            QTest::keyClick(m, Qt::Key_Return);
        }
    });
    flow.showConfirmation(QStringLiteral("版本更新"), QStringLiteral("是否升级？"),
                          FlowPromptStyle::VersionInfo,
                          [&called, &yes](bool v) { called = true; yes = v; });
    QVERIFY(called);
    QVERIFY(!yes);
    host.hide();
}

void ShellSmokeTest::validationFailureKeepsNonEmptyResultTableRows()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    configService.setValue(core::kMainWindowGeometry, QByteArray());
    configureStations(config);

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    BusyOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.setStationNameCompleter(shellStationDirectory());
    window.show();

    app::TrainTableController *table = window.findChild<app::TrainTableController *>();
    QVERIFY(table != nullptr);
    core::TicketQueryResult qr;
    qr.stationMap.insert(QStringLiteral("BJP"), QStringLiteral("北京"));
    qr.stationMap.insert(QStringLiteral("SHH"), QStringLiteral("上海"));
    qr.trains.append(shellRawTrain(QStringLiteral("G123"), QStringLiteral("08:00")));
    table->present(qr);
    const int rowsBefore = table->view()->model()->rowCount();
    QVERIFY(rowsBefore >= 1);

    // 手动查询把站名改成非法值 -> 校验失败但表格保留上一轮非空结果。
    QLineEdit *fromEdit = window.findChild<QLineEdit *>(QStringLiteral("fromStationEdit"));
    QVERIFY(fromEdit != nullptr);
    fromEdit->setText(QStringLiteral("不存在的车站XYZ123"));
    QPushButton *queryPb = window.findChild<QPushButton *>(QStringLiteral("queryButton"));
    QVERIFY(queryPb != nullptr);
    queryPb->click();

    QCOMPARE(table->view()->model()->rowCount(), rowsBefore);
    QLabel *errorLabel = window.findChild<QLabel *>(QStringLiteral("fieldError"));
    QVERIFY(errorLabel != nullptr);
    QVERIFY(!errorLabel->text().isEmpty());
    window.hide();
}

void ShellSmokeTest::historyDialogClearsOnlyAfterConfirmAndBatchLoads()
{
    LogDock dock;
    dock.setFlowBusyChecker([]() { return true; });
    for (int i = 0; i < 120; ++i) {
        dock.appendLog(QStringLiteral("submit-line-%1").arg(i));
    }

    QDialog *historyDialog = dock.findChild<QDialog *>(QStringLiteral("logHistoryDialog"));
    QPlainTextEdit *browser = dock.findChild<QPlainTextEdit *>(QStringLiteral("logHistoryBrowser"));
    QPushButton *clearPb = dock.findChild<QPushButton *>(QStringLiteral("logHistoryClearButton"));
    QVERIFY(historyDialog != nullptr && browser != nullptr && clearPb != nullptr);

    dock.showHistoryDialog();
    // 批量 setPlainText 一次性回填 120 行，无逐行重放多出的空块。
    QCOMPARE(browser->document()->blockCount(), 120);
    QVERIFY(historyDialog->windowTitle().contains(QStringLiteral("120")));
    historyDialog->hide();

    // 隐藏期间新增 30 行，重开一次批量回填 150 行。
    for (int i = 120; i < 150; ++i) {
        dock.appendLog(QStringLiteral("submit-line-%1").arg(i));
    }
    dock.showHistoryDialog();
    QCOMPARE(browser->document()->blockCount(), 150);
    QVERIFY(historyDialog->windowTitle().contains(QStringLiteral("150")));

    // 取消清空：默认按钮为“取消”，点击后历史原样保留。
    clickModalButtonByTextLater(QStringLiteral("取消"));
    clearPb->click();
    QCOMPARE(browser->document()->blockCount(), 150);
    QVERIFY(historyDialog->isVisible());

    // 确认清空：数据源与视图同步清空，重开不复活。
    clickModalButtonByTextLater(QStringLiteral("确认清空"));
    clearPb->click();
    QVERIFY(browser->toPlainText().isEmpty());
    historyDialog->close();
    dock.showHistoryDialog();
    QVERIFY(browser->toPlainText().isEmpty());
    historyDialog->close();
}

void ShellSmokeTest::frozenTrainMenuOpensDialogAndReceivesSnapshots()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeFrozenTrainService frozen;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr, &frozen);

    // 冻结车次入口统一在原生「操作」菜单中。
    QAction *frozenAction = nullptr;
    for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
        for (QAction *action : menu->actions()) {
            if (action->text() == QStringLiteral("冻结车次")) {
                frozenAction = action;
            }
        }
    }
    QVERIFY(frozenAction != nullptr);

    auto *dialog = window.findChild<FrozenTrainDialog *>();
    QVERIFY(dialog != nullptr);
    QVERIFY(!dialog->isVisible());

    frozenAction->trigger();
    QVERIFY(dialog->isVisible());
    // showEvent 主动拉取快照（executor 与测试同线程，post 同步执行）。
    QCOMPARE(frozen.frozenSnapshotRequests, 1);

    auto *table = dialog->findChild<QTableWidget *>(QStringLiteral("frozenTrainTable"));
    QVERIFY(table != nullptr);
    const core::TrainIdentifyKey key(QStringLiteral("G123"),
                                     QStringLiteral("北京南"), QStringLiteral("南京南"));
    emit frozen.frozenTrainsUpdated({{key, 42}});
    QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 1, 1000);
    QCOMPARE(table->item(0, 0)->text(), QStringLiteral("G123"));
    QCOMPARE(table->item(0, 3)->text(), QStringLiteral("42 秒"));

    table->selectRow(0);
    auto *unfreezeBtn = dialog->findChild<QPushButton *>(QStringLiteral("unfreezeSelectedButton"));
    QVERIFY(unfreezeBtn != nullptr && unfreezeBtn->isEnabled());
    unfreezeBtn->click();
    QCOMPARE(frozen.frozenRemovedKeys, QList<core::TrainIdentifyKey>{key});

    dialog->close();
    QVERIFY(!dialog->isVisible());
}

void ShellSmokeTest::barChartShortLabelsMinimumSizeAndFullSummary()
{
    BarChartView chart;
    QChartView *cv = chart.findChild<QChartView *>();
    QVERIFY(cv != nullptr && cv->chart() != nullptr);
    const QList<QAbstractAxis *> axes = cv->chart()->axes(Qt::Horizontal);
    QVERIFY(!axes.isEmpty());
    QBarCategoryAxis *axisX = qobject_cast<QBarCategoryAxis *>(axes.first());
    QVERIFY(axisX != nullptr);

    QStringList expected;
    expected << QStringLiteral("现在");
    for (int i = 1; i < 12; ++i) {
        expected << QStringLiteral("%1h").arg(i);
    }
    QCOMPARE(axisX->categories(), expected);
    QCOMPARE(axisX->titleText(), QStringLiteral("小时前"));
    QCOMPARE(chart.minimumSize(), QSize(720, 420));

    QLabel *summary = chart.findChild<QLabel *>(QStringLiteral("chartSummary"));
    QVERIFY(summary != nullptr);
    // 摘要只列出非零时段（全 0 时段不占行），全部为空时显示“暂无记录”。
    QCOMPARE(summary->text(), QStringLiteral("暂无记录"));
    QVector<int> d = {3, 1, 2, 0, 0, 1};
    chart.update(d);
    QCOMPARE(summary->text(), QStringLiteral("现在：提交 3 次、候补 2 次、失败合计 2 次"));
    QCOMPARE(chart.accessibleDescription(), summary->text());
    // 再次推入全 0 后原桶右移到 1 小时前，当前“现在”桶为空被跳过。
    QVector<int> zeros(6, 0);
    chart.update(zeros);
    QCOMPARE(summary->text(), QStringLiteral("1 小时前：提交 3 次、候补 2 次、失败合计 2 次"));
}

void ShellSmokeTest::logFilterOverlayMainClearConfirmAndHistoryExport()
{
    LogDock dock;
    dock.resize(820, 340);
    dock.show();
    QApplication::processEvents();

    QPlainTextEdit *browser = dock.findChild<QPlainTextEdit *>(QStringLiteral("logBrowser"));
    QLabel *overlay = dock.findChild<QLabel *>(QStringLiteral("logFilterEmptyHint"));
    QLabel *countLabel = dock.findChild<QLabel *>(QStringLiteral("logCountLabel"));
    QVERIFY(browser != nullptr && overlay != nullptr && countLabel != nullptr);
    QVERIFY(!overlay->isVisible());
    QVERIFY(!browser->placeholderText().isEmpty());

    dock.appendLog(QStringLiteral("info one"));
    dock.appendLog(QStringLiteral("info two"));
    dock.appendLog(QStringLiteral("info three"));
    QCOMPARE(browser->document()->blockCount(), 3);
    QVERIFY(!overlay->isVisible());

    QComboBox *filterCb = nullptr;
    for (QComboBox *cb : dock.findChildren<QComboBox *>()) {
        if (cb->findData(QStringLiteral("error")) >= 0) {
            filterCb = cb;
            break;
        }
    }
    QVERIFY(filterCb != nullptr);
    filterCb->setCurrentIndex(filterCb->findData(QStringLiteral("error")));
    QApplication::processEvents();

    // 过滤零命中：覆盖层显示但不写入文档，文档仍为空、计数为 0 / 3。
    QVERIFY(overlay->isVisible());
    QVERIFY(overlay->text().contains(QStringLiteral("没有匹配")));
    QCOMPARE(browser->toPlainText(), QString());
    QVERIFY(countLabel->text().contains(QStringLiteral("0 / 3")));
    QCOMPARE(overlay->geometry(), browser->viewport()->rect());

    // 缩放后覆盖层仍跟随 viewport。
    dock.resize(880, 380);
    QApplication::processEvents();
    QCOMPARE(overlay->geometry(), browser->viewport()->rect());

    filterCb->setCurrentIndex(filterCb->findData(QStringLiteral("all")));
    QApplication::processEvents();
    QVERIFY(!overlay->isVisible());
    QVERIFY(!browser->toPlainText().isEmpty());

    // 主运行日志“清空日志”按钮：取消保留、确认清空。
    QPushButton *clearPb = dock.findChild<QPushButton *>(QStringLiteral("logClearButton"));
    QVERIFY(clearPb != nullptr);
    clickModalButtonByTextLater(QStringLiteral("取消"));
    clearPb->click();
    QCOMPARE(browser->document()->blockCount(), 3);
    clickModalButtonByTextLater(QStringLiteral("确认清空"));
    clearPb->click();
    QVERIFY(browser->toPlainText().isEmpty());
    QVERIFY(!overlay->isVisible());

    // 历史提交窗口：合理默认尺寸/最小尺寸、标题、空态 placeholder 与导出按钮状态。
    QDialog *hd = dock.findChild<QDialog *>(QStringLiteral("logHistoryDialog"));
    QPlainTextEdit *hb = dock.findChild<QPlainTextEdit *>(QStringLiteral("logHistoryBrowser"));
    QPushButton *exportPb = dock.findChild<QPushButton *>(QStringLiteral("logHistoryExportButton"));
    QVERIFY(hd != nullptr && hb != nullptr && exportPb != nullptr);
    QVERIFY(hd->minimumSize().width() >= 720 && hd->minimumSize().height() >= 480);
    QVERIFY(!hb->placeholderText().isEmpty());
    dock.showHistoryDialog();
    QVERIFY(hd->windowTitle().contains(QStringLiteral("历史提交记录")));
    QVERIFY(!exportPb->isEnabled());
    hd->hide();

    dock.setFlowBusyChecker([]() { return true; });
    dock.appendLog(QStringLiteral("submit-payload"));
    dock.showHistoryDialog();
    QVERIFY(hd->isVisible());
    QVERIFY(hd->windowTitle().contains(QStringLiteral("1")));
    QVERIFY(exportPb->isEnabled());
    QVERIFY(hd->width() >= 900 && hd->height() >= 540);
    hd->close();
}

void ShellSmokeTest::moreButtonsAndCalendarIndicatorRenderArrows()
{
    QFile f(QStringLiteral(":/res/main.qss"));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString qss = QString::fromUtf8(f.readAll());
    QVERIFY(!qss.contains(QStringLiteral("image: none")));
    QVERIFY(qss.contains(QStringLiteral("QToolButton#moreButton::menu-indicator")));
    QVERIFY(qss.contains(QStringLiteral("QToolButton#headerMoreButton::menu-indicator")));
    QVERIFY(qss.contains(QStringLiteral("QTabBar::tab:focus")));
    QVERIFY(qss.contains(QStringLiteral("QPlainTextEdit:focus")));

    QWidget host;
    host.setStyleSheet(qss);
    host.resize(640, 160);
    QHBoxLayout *lay = new QHBoxLayout(&host);

    QToolButton *b1 = new QToolButton(&host);
    b1->setObjectName(QStringLiteral("moreButton"));
    b1->setText(QStringLiteral("更多"));
    b1->setPopupMode(QToolButton::InstantPopup);
    QMenu *m1 = new QMenu(b1);
    m1->addAction(QStringLiteral("a"));
    b1->setMenu(m1);
    lay->addWidget(b1);

    QToolButton *b2 = new QToolButton(&host);
    b2->setObjectName(QStringLiteral("headerMoreButton"));
    b2->setText(QStringLiteral("更多"));
    b2->setPopupMode(QToolButton::InstantPopup);
    QMenu *m2 = new QMenu(b2);
    m2->addAction(QStringLiteral("b"));
    b2->setMenu(m2);
    lay->addWidget(b2);

    QCalendarWidget *cal = new QCalendarWidget(&host);
    lay->addWidget(cal);
    host.show();
    QApplication::processEvents();

    const auto countDarkPixelsInBand = [](const QImage &img, int xStart, int xEnd) {
        int count = 0;
        for (int y = 0; y < img.height(); ++y) {
            for (int x = qMax(0, xStart); x < qMin(img.width(), xEnd); ++x) {
                if (qRed(img.pixel(x, y)) < 220) {
                    ++count;
                }
            }
        }
        return count;
    };

    for (QToolButton *btn : {b1, b2}) {
        QVERIFY(btn->menu() != nullptr);
        QVERIFY(!btn->text().contains(QChar(0x25BE)));  // ▾ 由 ::menu-indicator 画，不写进文案
        btn->setFixedSize(btn->sizeHint().expandedTo(QSize(96, 32)));
        QApplication::processEvents();
        const QImage img = btn->grab().toImage().convertToFormat(QImage::Format_RGB32);
        // menu-indicator 规则：width 12、right 5（留 2px 余量扫描右侧 20px 带内右侧区域）。
        const int dark = countDarkPixelsInBand(img, img.width() - 20, img.width() - 3);
        QVERIFY2(dark >= 6, qPrintable(QStringLiteral("button %1 indicator dark pixels=%2 size=%3x%4")
                                         .arg(btn->objectName()).arg(dark)
                                         .arg(img.width()).arg(img.height())));
    }

    QToolButton *monthBtn = cal->findChild<QToolButton *>(QStringLiteral("qt_calendar_monthbutton"));
    QVERIFY(monthBtn != nullptr);
    monthBtn->setText(QStringLiteral("1"));  // 排除文字干扰，右带内深色像素只能来自下拉箭头
    monthBtn->updateGeometry();
    QApplication::processEvents();
    const QImage mImg = monthBtn->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const int mDark = countDarkPixelsInBand(mImg, mImg.width() - 20, mImg.width() - 1);
    QVERIFY2(mDark >= 4, qPrintable(QStringLiteral("month indicator dark pixels=%1 size=%2x%3")
                                      .arg(mDark).arg(mImg.width()).arg(mImg.height())));
}

void ShellSmokeTest::logBusLevelDrivesOnlyErrorFilter()
{
    core::LogBus bus;
    LogDock dock;
    dock.resize(820, 340);
    dock.wireLogBus(&bus);
    dock.show();
    QApplication::processEvents();

    QPlainTextEdit *browser = dock.findChild<QPlainTextEdit *>(QStringLiteral("logBrowser"));
    QLabel *countLabel = dock.findChild<QLabel *>(QStringLiteral("logCountLabel"));
    QVERIFY(browser != nullptr && countLabel != nullptr);

    // 真实错误文案不含“失败/错误/异常/超时”四个词，靠 LogBus 级别命中。
    bus.post(QStringLiteral("候补结果缺少候补单号"), core::LogBus::LevelError);
    // 反向样本：普通信息里恰好含“错误”二字，不得被误判为错误。
    bus.post(QStringLiteral("提示：这是一条含错误二字的普通说明"), core::LogBus::LevelInfo);
    QApplication::processEvents();

    QComboBox *filterCb = nullptr;
    for (QComboBox *cb : dock.findChildren<QComboBox *>()) {
        if (cb->findData(QStringLiteral("error")) >= 0) {
            filterCb = cb;
        }
    }
    QVERIFY(filterCb != nullptr);
    filterCb->setCurrentIndex(filterCb->findData(QStringLiteral("error")));
    QApplication::processEvents();

    const QString shown = browser->toPlainText();
    QVERIFY2(shown.contains(QStringLiteral("候补结果缺少候补单号")), qPrintable(shown));
    QVERIFY2(!shown.contains(QStringLiteral("普通说明")), qPrintable(shown));
    QVERIFY(countLabel->text().contains(QStringLiteral("1 / 2")));

    // focusErrorLogs：有结构化 Error 时切到只看错误，且能找到这条无关键词错误。
    dock.clearLog();
    QApplication::processEvents();
    filterCb->setCurrentIndex(filterCb->findData(QStringLiteral("all")));
    bus.post(QStringLiteral("普通信息两条之一"), core::LogBus::LevelInfo);
    bus.post(QStringLiteral("普通信息两条之二"), core::LogBus::LevelInfo);
    QApplication::processEvents();
    dock.focusErrorLogs();
    QApplication::processEvents();
    QCOMPARE(filterCb->currentData().toString(), QStringLiteral("all"));

    bus.post(QStringLiteral("缺少关键回包字段"), core::LogBus::LevelError);
    QApplication::processEvents();
    dock.focusErrorLogs();
    QApplication::processEvents();
    QCOMPARE(filterCb->currentData().toString(), QStringLiteral("error"));
    QVERIFY(browser->toPlainText().contains(QStringLiteral("缺少关键回包字段")));
    dock.hide();
}

void ShellSmokeTest::settingDialogEscPersistsGeometryAndLastTab()
{
    ConfigData config;
    core::ConfigService settings;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    app::NotificationService notifications(&executor, nullptr, &config, &logBus);

    const int targetTab = 3;
    {
        SettingDialog dialog(&notifications, &config, settings);
        dialog.setUp();
        dialog.resize(780, 520);
        dialog.move(120, 130);
        dialog.show();
        QTabWidget *tabs = dialog.findChild<QTabWidget *>(QStringLiteral("settingsTabs"));
        QVERIFY(tabs != nullptr && tabs->count() > targetTab);
        tabs->setCurrentIndex(targetTab);
        QApplication::processEvents();

        // Esc 走 reject()→done()，不触发 closeEvent，也必须落盘几何与页签。
        QTest::keyClick(&dialog, Qt::Key_Escape);
        QApplication::processEvents();
        QVERIFY(!dialog.isVisible());
        QCOMPARE(settings.value(core::kSettingsDialogTabIndex).toInt(), targetTab);
        const QByteArray savedGeo = settings.value(core::kSettingsDialogGeometry).toByteArray();
        QVERIFY(!savedGeo.isEmpty());
    }

    SettingDialog reopened(&notifications, &config, settings);
    reopened.setUp();
    QTabWidget *tabs2 = reopened.findChild<QTabWidget *>(QStringLiteral("settingsTabs"));
    QVERIFY(tabs2 != nullptr);
    QCOMPARE(tabs2->currentIndex(), targetTab);
}

void ShellSmokeTest::paymentFailureAndAboutUseUserFacingText()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    QList<QPair<QString, int>> busEntries;
    connect(&logBus, &core::LogBus::messageLogged, &logBus,
            [&busEntries](const QDateTime &, const QString &msg, int level) {
                busEntries.append(qMakePair(msg, level));
            });

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.show();
    QApplication::processEvents();

    QLabel *toast = window.findChild<QLabel *>(QStringLiteral("toast"));
    QVERIFY(toast != nullptr);

    emit pay.paymentFinished(core::payflow::PayIdle, QStringLiteral("session-expired"),
                             QStringLiteral("登录状态已失效"));
    QApplication::processEvents();
    QString statusMsg = window.statusBar()->currentMessage();
    QVERIFY(!statusMsg.isEmpty());
    QVERIFY(!statusMsg.contains(QStringLiteral("session-expired")));
    QVERIFY(!statusMsg.contains(QStringLiteral("[session-expired]")));
    QVERIFY(!toast->text().contains(QStringLiteral("session-expired")));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("登录")));

    // 原始枚举 token 只出现在诊断日志中，且带结构化 Error 级别。
    bool rawTokenLoggedAsError = false;
    for (const auto &entry : busEntries) {
        if (entry.first.contains(QStringLiteral("session-expired"))
            && entry.second >= core::LogBus::LevelError) {
            rawTokenLoggedAsError = true;
        }
    }
    QVERIFY(rawTokenLoggedAsError);

    emit pay.paymentFinished(core::payflow::PayIdle, QStringLiteral("transient"), QString());
    QApplication::processEvents();
    statusMsg = window.statusBar()->currentMessage();
    QVERIFY(statusMsg.contains(QStringLiteral("网络")));
    QVERIFY(!statusMsg.contains(QStringLiteral("transient")));
    QVERIFY(!toast->text().contains(QStringLiteral("transient")));

    // 快捷键用 QKeySequence 规范化，菜单省略号统一为 …，不再混用三个半角点。
    QAction *quitAction = findActionByShortcut(&window, QKeySequence(Qt::CTRL | Qt::Key_Q));
    QVERIFY(quitAction != nullptr);
    const QList<QAction *> menuActions = window.findChildren<QAction *>();
    QVERIFY(menuActions.size() > 5);
    for (QAction *a : menuActions) {
        QVERIFY2(!a->text().contains(QStringLiteral("...")), qPrintable(a->text()));
    }

    // 关于对话框给出许可证与项目地址、不再保留旧文案，外链可点击。
    bool aboutChecked = false;
    QTimer timer;
    // 重复重试：macOS/慢启动下 50ms 时对话框可能尚未显示，单次定时器会错过。
    timer.setInterval(20);
    connect(&timer, &QTimer::timeout, &window, [&timer, &aboutChecked]() {
        for (QWidget *w : QApplication::topLevelWidgets()) {
            QMessageBox *box = qobject_cast<QMessageBox *>(w);
            if (box == nullptr || !box->isVisible()) {
                continue;
            }
            QLabel *label = box->findChild<QLabel *>(QStringLiteral("qt_msgbox_label"));
            if (label == nullptr) {
                continue;
            }
            const QString html = label->text();
            aboutChecked = html.contains(QStringLiteral(
                               "https://github.com/zezeez/12306-yunying/"))
                           && html.contains(QStringLiteral("项目地址"))
                           && html.contains(QStringLiteral("非 12306 官方客户端"))
                           && html.contains(QStringLiteral("开源许可证"))
                           && html.contains(QStringLiteral("GPL-3.0"))
                           && !html.contains(QStringLiteral("&&"))
                           && !html.contains(QStringLiteral("gethelp@88.com"))
                           && !html.contains(QStringLiteral("op9.top"))
                           && !html.contains(QStringLiteral("THISVERSION"));
            QVERIFY(label->openExternalLinks());
            timer.stop();
            box->close();
            return;
        }
    });
    timer.start();
    QAction *aboutAction = nullptr;
    for (QAction *a : window.findChildren<QAction *>()) {
        if (a->text() == QStringLiteral("关于…")) aboutAction = a;
    }
    QVERIFY(aboutAction != nullptr);
    aboutAction->trigger();
    QVERIFY(aboutChecked);
}



void ShellSmokeTest::candidatePageLabelsHintsAndDuplicateRule()
{
    ConfigData config;
    const QDate today = QDate::currentDate();
    config.userConfig.tourDate = today.addDays(2).toString(QStringLiteral("yyyy-MM-dd"));
    core::ConfigService service;
    service.setValue(core::kCandidateSettingCandidateTicket, true);
    service.setValue(core::kCandidateSettingExtraDateEn, true);
    service.setValue(core::kCandidateSettingExtraDate2En, true);
    service.setValue(core::kCandidateSettingExtraDate,
                     today.addDays(3).toString(QStringLiteral("yyyy-MM-dd")));
    service.setValue(core::kCandidateSettingExtraDate2,
                     today.addDays(4).toString(QStringLiteral("yyyy-MM-dd")));

    QTabWidget tabs;
    app::CandidateSettingsPage page(service, &config, nullptr);
    page.build(&tabs);
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);

    QGroupBox *group = nullptr;
    for (QGroupBox *g : root->findChildren<QGroupBox *>()) {
        if (g->title() == QStringLiteral("候补策略")) {
            group = g;
        }
    }
    QVERIFY(group != nullptr);
    QComboBox *endCombo = root->findChild<QComboBox *>(QStringLiteral("candidateEndTimeCombo"));
    QVERIFY(endCombo != nullptr && group->isAncestorOf(endCombo));

    QCheckBox *cb1 = root->findChild<QCheckBox *>(QStringLiteral("extraCandidateDate1Cb"));
    QCheckBox *cb2 = root->findChild<QCheckBox *>(QStringLiteral("extraCandidateDate2Cb"));
    QDateEdit *d1 = root->findChild<QDateEdit *>(QStringLiteral("extraCandidateDate1Edit"));
    QDateEdit *d2 = root->findChild<QDateEdit *>(QStringLiteral("extraCandidateDate2Edit"));
    QLabel *dupHint = root->findChild<QLabel *>(QStringLiteral("candidateDateDuplicateHint"));
    QLabel *strategyHint = root->findChild<QLabel *>(QStringLiteral("candidateStrategyHint"));
    QVERIFY(cb1 && cb2 && d1 && d2 && dupHint && strategyHint);
    QCOMPARE(cb1->text(), QStringLiteral("额外候补日期 1："));
    QCOMPARE(cb2->text(), QStringLiteral("额外候补日期 2："));
    for (QCheckBox *cb : root->findChildren<QCheckBox *>()) {
        QVERIFY(!cb->text().contains(QStringLiteral("顺位")));
        QVERIFY(!cb->text().contains(QStringLiteral("额外的候补日期：")));
    }
    for (const char *obj : {"onlyCandidateCb", "prioCandidateCb", "forceCandidateCb"}) {
        QCheckBox *cb = root->findChild<QCheckBox *>(QString::fromLatin1(obj));
        QVERIFY(cb != nullptr);
        QVERIFY(!cb->toolTip().isEmpty());
        QVERIFY(!cb->accessibleDescription().isEmpty());
    }
    QVERIFY(strategyHint->text().contains(QStringLiteral("并非三选一")));

    // 初始无重复：非错误态。
    QCOMPARE(dupHint->property("state").toString(), QStringLiteral("pending"));

    // 日期 1 与乘车日期相同 -> 明确提示将被忽略。
    d1->setDate(today.addDays(2));
    QApplication::processEvents();
    QCOMPARE(dupHint->property("state").toString(), QStringLiteral("error"));
    QVERIFY(dupHint->text().contains(QStringLiteral("额外候补日期 1 与乘车日期相同")));

    // 日期 2 与日期 1 取值相同 -> 日期 2 被忽略（后端非顺位，但去重真实存在）。
    d1->setDate(today.addDays(3));
    d2->setDate(today.addDays(3));
    QApplication::processEvents();
    QCOMPARE(dupHint->property("state").toString(), QStringLiteral("error"));
    QVERIFY(dupHint->text().contains(QStringLiteral("额外候补日期 2 与额外候补日期 1 相同")));

    // 改成互不相同的非乘车日 -> 恢复普通说明。
    d2->setDate(today.addDays(4));
    QApplication::processEvents();
    QCOMPARE(dupHint->property("state").toString(), QStringLiteral("pending"));
}

void ShellSmokeTest::settingsPagesGridAndRightAlignedFormLayouts()
{
    ConfigData config;
    core::ConfigService service;

    {
        QTabWidget tabs;
        app::GeneralSettingsPage page(service, &config, nullptr);
        page.build(&tabs);
        QWidget *root = tabs.widget(0);
        QVERIFY(root != nullptr);
        // 筛选分组已移出一般设置页，单独由 FilterDialog 承载。
        QVERIFY(root->findChild<QCheckBox *>(QStringLiteral("trainTypeAllCb")) == nullptr);
        QVERIFY(root->findChild<QLayout *>(QStringLiteral("trainTypeFlowLayout")) == nullptr);
    }

    {
        FilterDialog dialog(service, &config);
        QWidget *root = &dialog;
        QCheckBox *allCb = root->findChild<QCheckBox *>(QStringLiteral("trainTypeAllCb"));
        QVERIFY(allCb != nullptr);
        QLayout *flow = root->findChild<QLayout *>(QStringLiteral("trainTypeFlowLayout"));
        QVERIFY(flow != nullptr);
        QVERIFY(flow->indexOf(allCb) >= 0);
        auto flowBoxes = [flow]() {
            QList<QCheckBox *> boxes;
            for (int i = 0; i < flow->count(); ++i) {
                boxes.append(qobject_cast<QCheckBox *>(flow->itemAt(i)->widget()));
            }
            boxes.removeAll(nullptr);
            return boxes;
        };
        // 全选 + 15 个车型全部进同一个流式布局。
        QCOMPARE(flowBoxes().size(), 16);
        auto collectRowGaps = [](const QList<QRect> &rects) {
            QMap<int, QList<QRect>> byRow;
            for (const QRect &r : rects) {
                byRow[r.y()].append(r);
            }
            QList<int> gaps;
            for (auto it = byRow.begin(); it != byRow.end(); ++it) {
                QList<QRect> rowRects = it.value();
                std::sort(rowRects.begin(), rowRects.end(),
                          [](const QRect &l, const QRect &r2) { return l.left() < r2.left(); });
                for (int i = 1; i < rowRects.size(); ++i) {
                    gaps.append(rowRects.at(i).left() - rowRects.at(i - 1).right());
                }
            }
            return gaps;
        };
        auto laidOut = [root, flow, &flowBoxes](int width) {
            root->resize(width, 500);
            // activate() 有已激活标志，resize 后必须先 invalidate 再激活才会重排。
            if (root->layout() != nullptr) {
                root->layout()->invalidate();
                root->layout()->activate();
            }
            flow->invalidate();
            flow->activate();
            QList<QRect> rects;
            const QList<QCheckBox *> boxes = flowBoxes();
            for (QCheckBox *cb : boxes) {
                rects.append(QRect(cb->mapTo(root, QPoint(0, 0)), cb->size()));
            }
            return rects;
        };

        // 紧凑流式：所有排统一 10px 基础间距、靠左排，行尾留空、不拉伸铺满。
        const QList<QRect> wideRects = laidOut(980);
        QCOMPARE(wideRects.size(), 16);
        {
            const QList<int> gaps = collectRowGaps(wideRects);
            QVERIFY(gaps.size() >= 2);
            QVERIFY2(*std::max_element(gaps.begin(), gaps.end())
                         - *std::min_element(gaps.begin(), gaps.end()) <= 2,
                     "所有排的水平间距应统一为基础间隔");
        }

        // 窄窗 640px：放不下自动换行，不溢出、不横向重叠、间距仍统一。
        const QList<QRect> narrowRects = laidOut(640);
        for (const QRect &r : narrowRects) {
            QVERIFY2(r.right() < 640, "窄窗下车型不得溢出窗口右缘");
        }
        for (int i = 0; i < narrowRects.size(); ++i) {
            for (int j = i + 1; j < narrowRects.size(); ++j) {
                const QRect &a = narrowRects.at(i);
                const QRect &b = narrowRects.at(j);
                if (a.y() == b.y()) {
                    QVERIFY2(a.right() < b.left() || b.right() < a.left(),
                             "同一行车型不得横向重叠");
                }
            }
        }
        {
            const QList<int> gaps = collectRowGaps(narrowRects);
            QVERIFY(gaps.size() >= 2);
            QVERIFY2(*std::max_element(gaps.begin(), gaps.end())
                         - *std::min_element(gaps.begin(), gaps.end()) <= 2,
                     "窄窗下各排间距也应统一");
        }
    }

    {
        QTabWidget tabs;
        app::NotifySettingsPage page(service, &config, nullptr);
        page.build(&tabs);
        QWidget *root = tabs.widget(0);
        QVERIFY(root != nullptr && root->findChild<QFormLayout *>() != nullptr);
        for (const char *txt : {"发件人", "授权码", "收件人", "SMTP 服务器", "SMTP 端口"}) {
            QLabel *found = nullptr;
            for (QLabel *la : root->findChildren<QLabel *>()) {
                if (la->text() == QString::fromUtf8(txt)) {
                    found = la;
                }
            }
            QVERIFY2(found != nullptr, txt);
            QVERIFY(found->alignment() & Qt::AlignRight);
            QVERIFY(found->buddy() != nullptr);
        }
    }

    {
        QTabWidget tabs;
        app::CdnSettingsPage page(service, &config, nullptr);
        page.build(&tabs);
        QWidget *root = tabs.widget(0);
        QVERIFY(root != nullptr && root->findChild<QFormLayout *>() != nullptr);
        for (const char *txt : {"代理端口", "解析方式", "地域", "可选 CDN 节点"}) {
            QLabel *found = nullptr;
            for (QLabel *la : root->findChildren<QLabel *>()) {
                if (la->text() == QString::fromUtf8(txt)) {
                    found = la;
                }
            }
            QVERIFY2(found != nullptr, txt);
            QVERIFY(found->alignment() & Qt::AlignRight);
            QVERIFY(found->buddy() != nullptr);
        }
    }
}

void ShellSmokeTest::paymentFailureUserTextChineseMapping()
{
    const char *tokens[] = {"transient", "session-expired", "business-rejected",
                            "protocol", "fatal", "unknown-token", "session_expired_v2"};
    for (const char *raw : tokens) {
        const QString token = QString::fromLatin1(raw);
        const QString text = app::paymentFailureUserText(token);
        QVERIFY(!text.isEmpty());
        QVERIFY(!text.contains(token));
        bool hasHan = false;
        for (const QChar &ch : text) {
            if (ch.unicode() >= 0x4E00 && ch.unicode() <= 0x9FFF) {
                hasHan = true;
                break;
            }
        }
        QVERIFY2(hasHan, qPrintable(text));
    }
    QVERIFY(app::paymentFailureUserText(QStringLiteral("session-expired")).contains(QStringLiteral("登录")));
    QVERIFY(app::paymentFailureUserText(QStringLiteral("transient")).contains(QStringLiteral("超时")));
}

void ShellSmokeTest::compactRefreshHintAndToolMenu()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    // 顶栏重复「工具」菜单已移除，原生菜单栏为唯一完整目录。
    QVERIFY(window.findChild<QToolButton *>(QStringLiteral("headerMoreButton")) == nullptr);
    QVERIFY(window.findChild<QPushButton *>(QStringLiteral("sellTimeQueryButton")) == nullptr
            || window.findChild<QPushButton *>(QStringLiteral("sellTimeQueryButton"))->parent()
                   != window.findChild<QWidget *>(QStringLiteral("queryBar")));

    // 操作菜单提供起售查询，紧凑模式下不依赖顶栏入口。
    bool hasSellTimeInOperationMenu = false;
    for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
        if (menu->title().contains(QStringLiteral("操作"))) {
            for (QAction *a : menu->actions()) {
                if (a->text().contains(QStringLiteral("起售查询"))) {
                    hasSellTimeInOperationMenu = true;
                }
            }
        }
    }
    QVERIFY(hasSellTimeInOperationMenu);

    window.resize(900, 700);
    QApplication::processEvents();
    QToolButton *listToggle = window.findChild<QToolButton *>(QStringLiteral("listToggle"));
    QWidget *listPanel = window.findChild<QWidget *>(QStringLiteral("listPanel"));
    QVERIFY(listToggle != nullptr && listPanel != nullptr);
    QVERIFY(window.width() < 1100);
    QVERIFY(listToggle->isChecked());
    QVERIFY2(listToggle->text().contains(QStringLiteral("已折叠（窄窗口）")),
             qPrintable(listToggle->text()));
    QVERIFY(!listPanel->isVisibleTo(&window));
    int visibleGrabButtons = 0;
    for (QPushButton *pb : window.findChildren<QPushButton *>()) {
        if (pb->objectName() == QLatin1String("primaryButton")
            && pb->text().contains(QStringLiteral("抢票")) && pb->isVisibleTo(&window)) {
            ++visibleGrabButtons;
        }
    }
    QCOMPARE(visibleGrabButtons, 1);
    QLabel *refreshHint = window.findChild<QLabel *>(QStringLiteral("refreshHint"));
    QVERIFY(refreshHint != nullptr && !refreshHint->isHidden());
}


void ShellSmokeTest::logDockEnlargedHeightWhenOpenedAfterHiddenStart()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    QWidget geometrySource;
    const QRect scrAvail = QGuiApplication::primaryScreen()->availableGeometry();
    const int srcW = qMin(1100, scrAvail.width() - 40);
    const int srcH = qMin(700, scrAvail.height() - 40);
    geometrySource.resize(srcW, srcH);
    configService.setValue(core::kMainWindowGeometry, geometrySource.saveGeometry());
    // 复现用户现场：上次用 X 关掉过日志栏，保存的偏好是 false。
    configService.setValue(core::kMainWindowLogVisible, false);

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.show();
    QDockWidget *logDock = window.findChild<QDockWidget *>(QStringLiteral("logDock"));
    QVERIFY(logDock != nullptr);
    QVERIFY(!logDock->isVisible());

    QAction *toggleAction = nullptr;
    for (QAction *a : window.findChildren<QAction *>()) {
        if (a->isCheckable() && a->text() == QStringLiteral("运行日志")) {
            toggleAction = a;
            break;
        }
    }
    QVERIFY(toggleAction != nullptr);
    toggleAction->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(logDock->isVisible(), 3000);
    // 主窗口高度按恢复的几何还原，宽度不小于恢复值（若低于主窗口固有最小宽度则由 Qt 最小宽度兜底）。
    QVERIFY2(qAbs(window.height() - srcH) <= 12 && window.width() >= srcW,
             qPrintable(QStringLiteral("window size changed unexpectedly: %1x%2 expected height %3")
                            .arg(window.width()).arg(window.height()).arg(srcH)));
    if (scrAvail.height() >= 760) {
        QTRY_VERIFY_WITH_TIMEOUT(logDock->height() >= 250 && logDock->height() <= 305, 3000);
        QVERIFY2(logDock->height() >= 250 && logDock->height() <= 305,
                 qPrintable(QStringLiteral("winH=%1 dockH=%2").arg(window.height()).arg(logDock->height())));
    }
    QVERIFY2(logDock->sizeHint().height() >= 255,
             qPrintable(QStringLiteral("dockH=%1 minH=%2 sizeHintH=%3")
                            .arg(logDock->height())
                            .arg(logDock->minimumHeight())
                            .arg(logDock->sizeHint().height())));
}

void ShellSmokeTest::logDockPreferenceOnlyChangesOnExplicitUserActions()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    configService.setValue(core::kMainWindowLogVisible, true);

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.show();
    QApplication::processEvents();
    QDockWidget *logDock = window.findChild<QDockWidget *>(QStringLiteral("logDock"));
    QVERIFY(logDock != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(logDock->isVisible(), 3000);

    // 程序性隐藏（最小化主窗口/拖动 dock 在平台层都会落到这里）不得改写偏好。
    logDock->hide();
    QApplication::processEvents();
    QVERIFY(configService.value(core::kMainWindowLogVisible).toBool());

    // dock 标题栏 X 的显式关闭才把偏好置为 false，并即时落盘（不依赖 closeEvent）。
    logDock->show();
    QApplication::processEvents();
    logDock->close();
    QApplication::processEvents();
    QVERIFY(!logDock->isVisible());
    QVERIFY(!configService.value(core::kMainWindowLogVisible).toBool());

    // 菜单 action 与 dock 自带右键切换都双向同步偏好。
    QAction *toggleAction = nullptr;
    for (QAction *a : window.findChildren<QAction *>()) {
        if (a->isCheckable() && a->text() == QStringLiteral("运行日志")) {
            toggleAction = a;
            break;
        }
    }
    QVERIFY(toggleAction != nullptr);
    toggleAction->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(logDock->isVisible(), 3000);
    QVERIFY(configService.value(core::kMainWindowLogVisible).toBool());

    logDock->toggleViewAction()->trigger();
    QApplication::processEvents();
    QVERIFY(!logDock->isVisible());
    QVERIFY(!configService.value(core::kMainWindowLogVisible).toBool());
}

void ShellSmokeTest::logDockMonospaceNoWrapErrorColorAndSearchHighlight()
{
    LogDock dock;
    QPlainTextEdit *browser = dock.findChild<QPlainTextEdit *>(QStringLiteral("logBrowser"));
    QPlainTextEdit *history = dock.findChild<QPlainTextEdit *>(QStringLiteral("logHistoryBrowser"));
    QVERIFY(browser != nullptr && history != nullptr);
    // 日志默认按控件宽度软换行（logdock 不再强制 NoWrap），长行便于直接阅读。
    QCOMPARE(browser->lineWrapMode(), QPlainTextEdit::WidgetWidth);
    QCOMPARE(history->lineWrapMode(), QPlainTextEdit::WidgetWidth);
    QCOMPARE(browser->horizontalScrollBarPolicy(), Qt::ScrollBarAsNeeded);
    QVERIFY(browser->font().family().contains(QStringLiteral("Mono"), Qt::CaseInsensitive)
            || browser->font().family().contains(QStringLiteral("Consolas"), Qt::CaseInsensitive));

    dock.appendLog(QStringLiteral("alpha-beta"), core::LogBus::LevelError);
    QTextCursor cursor(browser->document());
    cursor.movePosition(QTextCursor::Start);
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    QCOMPARE(cursor.charFormat().foreground().color(), QColor(QStringLiteral("#B91C1C")));

    QLineEdit *search = dock.findChild<QLineEdit *>();
    QVERIFY(search != nullptr);
    search->setText(QStringLiteral("beta"));
    QTRY_VERIFY(!browser->extraSelections().isEmpty());
}

void ShellSmokeTest::statusBarAccountToneCdnInfoAndDpiIcon()
{
    QStatusBar bar;
    StatusBarPanel panel(&bar);
    QLabel *account = bar.findChild<QLabel *>(QStringLiteral("statusAccount"));
    QLabel *state = bar.findChild<QLabel *>(QStringLiteral("flowState"));
    QLabel *cdn = bar.findChild<QLabel *>(QStringLiteral("statusCdn"));
    QVERIFY(account && state && cdn);

    panel.setLoginState(false, QStringLiteral("ignored"));
    QVERIFY(account->isHidden());
    panel.setLoginState(true, QStringLiteral("zhangsan"));
    QVERIFY(!account->isHidden());
    QVERIFY(account->text().contains(QStringLiteral("zhangsan")));

    panel.setFlowState(QStringLiteral("抢票失败"), QStringLiteral("error"));
    QCOMPARE(state->property("tone").toString(), QStringLiteral("error"));
    panel.setFlowState(QStringLiteral("空闲"), QString());
    QCOMPARE(state->property("tone").toString(), QString());

    panel.setCdnInfo(QStringLiteral("CDN：1.2.3.4"));
    QVERIFY(!cdn->isHidden());
    QCOMPARE(cdn->text(), QStringLiteral("CDN：1.2.3.4"));

    panel.setNetQuality(120);
    QList<QLabel *> labels = bar.findChildren<QLabel *>();
    QLabel *iconLabel = nullptr;
    for (QLabel *l : labels) {
        if (!l->pixmap(Qt::ReturnByValue).isNull()
            && l->toolTip().contains(QStringLiteral("ms"))) {
            iconLabel = l;
            break;
        }
    }
    QVERIFY(iconLabel != nullptr);
    QVERIFY(!iconLabel->toolTip().isEmpty());
}

void ShellSmokeTest::deliveryResultFailureShowsInTicketedBanner()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    core::notify::TicketedNotice notice;
    notice.trainCode = QStringLiteral("G1");
    notice.travelDate = QStringLiteral("2026-12-28");
    QVERIFY(QMetaObject::invokeMethod(&window, "showTicketedBanner",
                                      Q_ARG(core::notify::TicketedNotice, notice)));
    QLabel *hint = window.findChild<QLabel *>(QStringLiteral("notificationDeliveryHint"));
    QVERIFY(hint != nullptr);
    QVERIFY(hint->isHidden());

    auto *notifications = window.findChild<app::NotificationService *>();
    QVERIFY(notifications != nullptr);
    emit notifications->deliveryResult(QStringLiteral("邮件"), false,
                                       QStringLiteral("邮件通知发送失败，错误详情：认证失败"), true);
    QTRY_VERIFY(!hint->isHidden());
    QVERIFY(hint->text().contains(QStringLiteral("检查通知设置")));
    QVERIFY(hint->text().contains(QStringLiteral("notify")));
}

void ShellSmokeTest::ticketedBannerOmitsPassengers()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    QLabel *banner = window.findChild<QLabel *>(QStringLiteral("successBannerLabel"));
    QVERIFY(banner != nullptr);

    core::notify::TicketedNotice candidate;
    candidate.kind = core::notify::TicketedKind::Candidate;
    candidate.trainCode = QStringLiteral("G1");
    candidate.passengers = {QStringLiteral("张三"), QStringLiteral("李四")};
    QVERIFY(QMetaObject::invokeMethod(&window, "showTicketedBanner",
                                      Q_ARG(core::notify::TicketedNotice, candidate)));
    QVERIFY(banner->text().contains(QStringLiteral("候补兑现成功")));
    QVERIFY(banner->text().contains(QStringLiteral("20 分钟内完成支付")));
    QVERIFY(!banner->text().contains(QStringLiteral("张三")));
    QVERIFY(!banner->text().contains(QStringLiteral("李四")));

    core::notify::TicketedNotice order;
    order.kind = core::notify::TicketedKind::Order;
    order.passengers = {QStringLiteral("张三")};
    QVERIFY(QMetaObject::invokeMethod(&window, "showTicketedBanner",
                                      Q_ARG(core::notify::TicketedNotice, order)));
    QVERIFY(banner->text().contains(QStringLiteral("出票成功")));
    QVERIFY(!banner->text().contains(QStringLiteral("张三")));
}

void ShellSmokeTest::settingsPagesUseUnifiedNamingAndAuthCodeToggle()
{
    ConfigData config;
    core::ConfigService settings;
    core::LogBus log;
    app::NotificationService notifications(nullptr, nullptr, &config, &log);
    SettingDialog dialog(&notifications, &config, settings);
    dialog.setUp();
    QTabWidget *tabs = dialog.findChild<QTabWidget *>(QStringLiteral("settingsTabs"));
    QVERIFY(tabs != nullptr);
    QStringList names;
    for (int i = 0; i < tabs->count(); ++i) {
        names << tabs->tabText(i);
    }
    QCOMPARE(names.size(), 9);
    QVERIFY(names.contains(QStringLiteral("外观")));
    QCOMPARE(names.at(1), QStringLiteral("外观"));
    QVERIFY(names.contains(QStringLiteral("CDN 设置")));
    QVERIFY(names.contains(QStringLiteral("邮件通知设置")));
    QVERIFY(names.contains(QStringLiteral("微信通知设置")));
    QVERIFY(names.contains(QStringLiteral("Webhook 通知设置")));
    QCOMPARE(names.last(), QStringLiteral("CDN 设置"));

    QPushButton *toggle = nullptr;
    bool found = false;
    for (QPushButton *b : dialog.findChildren<QPushButton *>()) {
        if (b->accessibleName() == QStringLiteral("显示或隐藏授权码")) {
            toggle = b;
            found = true;
            break;
        }
    }
    QVERIFY(found);
    // 默认未启用邮件通知时该凭据区被禁用，先启用再切换显示/隐藏。
    for (QCheckBox *cb : dialog.findChildren<QCheckBox *>()) {
        if (cb->text() == QStringLiteral("启用邮件通知")) {
            cb->setChecked(true);
            break;
        }
    }
    QVERIFY(toggle->isEnabled());
    toggle->click();
    QVERIFY(toggle->isChecked());
    QCOMPARE(toggle->text(), QStringLiteral("隐藏"));
}

void ShellSmokeTest::payMenuAndBannerShareBusyState()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    QAction *payAction = nullptr;
    for (QAction *a : window.findChildren<QAction *>()) {
        if (a->text().contains(QStringLiteral("支付未支付的订单"))) {
            payAction = a;
            break;
        }
    }
    QVERIFY(payAction != nullptr);
    payAction->trigger();
    QCOMPARE(pay.queryNoCompleteOrderCalls, 1);
    payAction->trigger();
    // 忙时提示且不重复发命令。
    QCOMPARE(pay.queryNoCompleteOrderCalls, 1);
    QLabel *toast = window.findChild<QLabel *>(QStringLiteral("toast"));
    QVERIFY(toast != nullptr);
    QTRY_VERIFY2(toast->text().contains(QStringLiteral("已有支付查询进行中")),
                 qPrintable(toast->text()));

    emit pay.paymentPageReady(QUrl(QStringLiteral("https://kyfw.12306.cn/otn/")));
    QApplication::processEvents();
    payAction->trigger();
    QCOMPARE(pay.queryNoCompleteOrderCalls, 2);
}

void ShellSmokeTest::autoPayPageReadyNotSwallowedWithoutManualRound()
{
    // 出票成功主动唤起支付走网络层 payAfterOrderSucceeded，不经 launchPayQuery，
    // GUI 侧支付轮号恒为 0。回归：pageReady 不得按轮号 0 静默丢弃，否则浏览器
    // 永远打不开（日志停在"正在打开支付页面..."）。
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    // 不经过任何手动入口：轮号保持 0，模拟自动唤起路径。
    emit pay.paymentPageReady(QUrl(QStringLiteral("https://kyfw.12306.cn/otn/")));
    QLabel *toast = window.findChild<QLabel *>(QStringLiteral("toast"));
    QVERIFY(toast != nullptr);
    // offscreen 平台 openUrl 不被支持，走"打开支付页面失败"分支；桌面平台
    // 走"已在浏览器中打开"。两种结局都证明 pageReady 未被静默吞掉（回归前
    // 轮号 0 直接 return，Toast 完全不出现）。
    QTRY_VERIFY2(toast->text().contains(QStringLiteral("已在浏览器中打开支付页面"))
                     || toast->text().contains(QStringLiteral("打开支付页面失败")),
                 qPrintable(toast->text()));
}

void ShellSmokeTest::barChartGridAndMaxCap()
{
    BarChartView chart;
    QChartView *cv = chart.findChild<QChartView *>();
    QVERIFY(cv != nullptr && cv->chart() != nullptr);
    QList<QAbstractAxis *> vAxes = cv->chart()->axes(Qt::Vertical);
    QVERIFY(!vAxes.isEmpty());
    auto *vAxis = qobject_cast<QValueAxis *>(vAxes[0]);
    QVERIFY(vAxis != nullptr && vAxis->isGridLineVisible());
    QCOMPARE(vAxis->gridLineColor(), QColor(QStringLiteral("#E5E7EB")));
    QVector<int> d(6, 0);
    d[0] = 120;
    chart.update(d);
    QVERIFY(vAxis->max() >= 140);
    QVERIFY(!chart.accessibleDescription().isEmpty());
    QCOMPARE(cv->accessibleDescription(), chart.accessibleDescription());
}

void ShellSmokeTest::listPanelStaysExpandedAtDefaultWidth()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    // 上次退出前清单处于打开状态，窗口几何为默认宽度 1200。
    configService.setValue(core::kMainWindowListVisible, true);
    QWidget geometrySource;
    geometrySource.resize(1200, 800);
    configService.setValue(core::kMainWindowGeometry, geometrySource.saveGeometry());

    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;
    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.show();
    window.resize(1200, 800);
    QApplication::processEvents();

    auto *listToggle = window.findChild<QToolButton *>(QStringLiteral("listToggle"));
    auto *listPanel = window.findChild<QWidget *>(QStringLiteral("listPanel"));
    QVERIFY(listToggle != nullptr && listPanel != nullptr);
    QVERIFY(listToggle->isChecked());
    QVERIFY2(!listToggle->text().contains(QStringLiteral("已折叠")),
             qPrintable(listToggle->text()));
    QVERIFY(listPanel->isVisibleTo(&window));
    // 清单展开时顶栏紧凑按钮必须让位，避免同时出现两个「开始抢票」。
    int visibleGrabButtons = 0;
    for (QPushButton *pb : window.findChildren<QPushButton *>()) {
        if (pb->objectName() == QLatin1String("primaryButton")
            && pb->text().contains(QStringLiteral("抢票")) && pb->isVisibleTo(&window)) {
            ++visibleGrabButtons;
        }
    }
    QCOMPARE(visibleGrabButtons, 1);
}

void ShellSmokeTest::networkFacadeForwardsRealImplSignals()
{
    // 真实 LoginClient/SupportClient 声明 Q_OBJECT 但自身无 signals：
    // methodOffset()==methodCount()==接口方法数；若转发器从实现类的
    // methodOffset() 起遍历，登录探测、二维码与站名目录信号会全部丢失。
    QCOMPARE(LoginClient::staticMetaObject.methodOffset(),
             LoginClient::staticMetaObject.methodCount());

    QThread worker;
    worker.start();
    QObject *ctx = new QObject;
    ctx->moveToThread(&worker);
    QObject::connect(&worker, &QThread::finished, ctx, &QObject::deleteLater);
    core::LogBus logBus;
    net::NetworkStack *stack = nullptr;
    QMetaObject::invokeMethod(ctx, [&]() {
        stack = new net::NetworkStack(logBus, {},
            []() { return std::make_shared<const ConfigData>(); },
            []() { return true; });
    }, Qt::BlockingQueuedConnection);

    auto alive = std::make_shared<std::atomic<bool>>(true);
    app::NetworkFacade facade(stack->executor(), stack->support(), stack->login(),
                              stack->pay(), stack->query(), stack->frozenTrainService(),
                              stack->saleTimeService(), stack->passengerService(),
                              stack->orderFlowService(), alive);

    bool probed = false;
    bool qrReceived = false;
    bool stationReceived = false;
    connect(facade.login(), &ILoginService::loginConfProbed, &facade,
            [&probed](bool isLogin) { probed = !isLogin; });
    connect(facade.login(), &ILoginService::qrCodeReceived, &facade,
            [&qrReceived](const core::QrCodePayload &) { qrReceived = true; });
    connect(facade.support(), &ISupportService::stationNamesReceived, &facade,
            [&stationReceived](const StationDirectory &) { stationReceived = true; });

    QVERIFY(QMetaObject::invokeMethod(stack->login(), "loginConfProbed", Qt::QueuedConnection,
                                      Q_ARG(bool, false)));
    QVERIFY(QMetaObject::invokeMethod(stack->login(), "qrCodeReceived", Qt::QueuedConnection,
                                      Q_ARG(core::QrCodePayload, core::QrCodePayload())));
    QVERIFY(QMetaObject::invokeMethod(stack->support(), "stationNamesReceived", Qt::QueuedConnection,
                                      Q_ARG(StationDirectory, StationDirectory())));
    QTRY_VERIFY(probed);
    QTRY_VERIFY(qrReceived);
    QTRY_VERIFY(stationReceived);

    facade.shutdown();
    QMetaObject::invokeMethod(ctx, [stack]() {
        delete stack;
        QThread::currentThread()->quit();
    }, Qt::QueuedConnection);
    worker.wait();
}

void ShellSmokeTest::networkFacadePostsAndForwardsSignals()
{
    QThread worker;
    worker.start();
    net::NetworkExecutor *executor = new net::NetworkExecutor();
    executor->moveToThread(&worker);

    FakeSupportService support;
    FakeLoginService login;
    auto alive = std::make_shared<std::atomic<bool>>(true);
    app::NetworkFacade facade(executor, &support, &login, nullptr, nullptr, nullptr, nullptr,
                              nullptr, nullptr, alive);

    bool probed = false;
    connect(facade.login(), &ILoginService::loginConfProbed, &facade,
            [&probed](bool isLogin) { probed = isLogin; });

    facade.login()->getLoginConf();
    QTRY_COMPARE(login.loginConfCalls, 1);
    login.emitLoginConf(true);
    QTRY_VERIFY(probed);

    // 关停后令牌失效、代理回收；此后界面不再接触任何网络域指针。
    facade.shutdown();
    QVERIFY(!alive->load(std::memory_order_acquire));
    QVERIFY(facade.login() == nullptr);
    QCOMPARE(login.loginConfCalls, 1);

    QMetaObject::invokeMethod(executor, &QObject::deleteLater, Qt::BlockingQueuedConnection);
    worker.quit();
    worker.wait();
}

void ShellSmokeTest::noticeCenterPrioritizesAndExpires()
{
    QLabel overflow;
    QWidget blocking, grab, success, frozen;
    app::ResultNoticeCenter center(&overflow);
    center.registerNotice(&blocking, app::ResultNoticeCenter::Blocking);
    center.registerNotice(&grab, app::ResultNoticeCenter::GrabRunning);
    center.registerNotice(&success, app::ResultNoticeCenter::SuccessOrPendingPay);
    center.registerNotice(&frozen, app::ResultNoticeCenter::Frozen);

    center.setActive(&grab, true);
    center.setActive(&success, true);
    center.setActive(&frozen, true);
    QVERIFY(grab.isVisible());
    QVERIFY(success.isVisible());
    QVERIFY(frozen.isHidden());
    QVERIFY(overflow.isVisible());
    QVERIFY(overflow.text().contains(QStringLiteral("还有 1 条提醒")));

    // 阻断性确认独占槽位，其余折叠。
    center.setActive(&blocking, true);
    QVERIFY(blocking.isVisible());
    QVERIFY(grab.isHidden());
    QVERIFY(success.isHidden());
    QVERIFY(overflow.text().contains(QStringLiteral("还有 3 条提醒")));

    center.setActive(&blocking, false);
    center.setTtl(&grab, 10);
    QVERIFY(grab.isVisible());
    QTest::qWait(30);
    center.refresh();
    QVERIFY(grab.isHidden());
}

void ShellSmokeTest::confirmationBarLongContentFitsWithoutClipping()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(50);

    app::FlowView *flow = window.findChild<app::FlowView *>();
    QVERIFY(flow != nullptr);
    QString question = QStringLiteral(
        "候补：未启用<br>定时抢票：未启用<br><br>"
        "日期：2027-01-02<br>出发：北京南<br>到达：上海虹桥<br><br>"
        "乘车人：张三、李四<br>席别：二等座、一等座<br>车次：");
    for (int i = 0; i < 50; ++i) {
        if (i > 0) {
            question += QStringLiteral("、");
        }
        question += QStringLiteral("G%1(北京南-上海虹桥)").arg(i + 1);
    }
    flow->showConfirmation(QStringLiteral("确认信息"), question,
                           FlowPromptStyle::Question, [](bool) {});
    QTest::qWait(100);

    QWidget *prompt = window.findChild<QWidget *>(QStringLiteral("inlinePrompt"));
    QLabel *label = window.findChild<QLabel *>(QStringLiteral("inlinePromptLabel"));
    QVERIFY(prompt != nullptr);
    QVERIFY(label != nullptr);
    QVERIFY(!prompt->isHidden());

    // 长内容多行换行时，标签高度必须达到 heightForWidth 所需，不能被布局压扁裁掉末尾行。
    const int needed = label->heightForWidth(label->width());
    QVERIFY2(label->height() >= needed,
             qPrintable(QStringLiteral("label height=%1 needed=%2 width=%3")
                            .arg(label->height()).arg(needed).arg(label->width())));

    // 长内容收进滚动区：滚动区高度受限，内部可滚动看到被裁掉的末尾行。
    QScrollArea *scroll = window.findChild<QScrollArea *>(QStringLiteral("inlinePromptScroll"));
    QVERIFY(scroll != nullptr);
    QVERIFY2(scroll->height() < needed,
             qPrintable(QStringLiteral("scroll height=%1 needed=%2")
                            .arg(scroll->height()).arg(needed)));
    QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
    // 滚动区上限必须落在整行边界：高度是行高整数倍，默认停在顶部时末行不会被半截裁掉。
    const int promptLineH = label->fontMetrics().lineSpacing();
    QVERIFY2(promptLineH > 0 && scroll->height() % promptLineH == 0,
             qPrintable(QStringLiteral("scrollH=%1 lineH=%2")
                            .arg(scroll->height()).arg(promptLineH)));

    // 窄窗口下滚动条出现会压缩正文宽度；滚到底时最后一行必须完整可见，不能被内容高度截掉。
    for (int w : {1600, 1400, 1200, 1100, 900, 760, 640}) {
        window.resize(w, 600);
        QTest::qWait(60);
        const int hfw = label->heightForWidth(label->width());
        QVERIFY2(label->height() >= hfw,
                 qPrintable(QStringLiteral("w=%1 label=%2 needed=%3 labelW=%4 keepW=%5")
                                .arg(w).arg(label->height()).arg(hfw).arg(label->width())
                                .arg(scroll->width())));
        scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
        QTest::qWait(20);
        const int bottom = label->mapTo(scroll->viewport(), QPoint(0, label->height())).y();
        QVERIFY2(bottom <= scroll->viewport()->height(),
                 qPrintable(QStringLiteral("w=%1 bottom=%2 viewportH=%3 contentH=%4 labelH=%5 needed=%6 max=%7")
                                .arg(w).arg(bottom).arg(scroll->viewport()->height())
                                .arg(scroll->widget()->height()).arg(label->height()).arg(hfw)
                                .arg(scroll->verticalScrollBar()->maximum())));
    }

    // 短内容时滚动区贴合内容高度，不出现多余滚动条。
    flow->showConfirmation(QStringLiteral("确认信息"), QStringLiteral("确认按当前条件开始抢票？"),
                           FlowPromptStyle::Question, [](bool) {});
    QTest::qWait(100);
    QVERIFY2(scroll->verticalScrollBar()->maximum() == 0,
             qPrintable(QStringLiteral("short content scroll max=%1 scrollHeight=%2")
                            .arg(scroll->verticalScrollBar()->maximum())
                            .arg(scroll->height())));
}

void ShellSmokeTest::confirmationBarSurvivesNoticeCenterRefresh()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.show();
    QTest::qWait(50);

    app::FlowView *flow = window.findChild<app::FlowView *>();
    QVERIFY(flow != nullptr);
    app::ResultNoticeCenter *noticeCenter = window.findChild<app::ResultNoticeCenter *>();
    QVERIFY(noticeCenter != nullptr);

    bool settled = false;
    bool accepted = true;
    flow->showConfirmation(QStringLiteral("确认抢票"), QStringLiteral("确认按当前条件开始抢票？"),
                           FlowPromptStyle::Question,
                           [&settled, &accepted](bool yes) {
                               settled = true;
                               accepted = yes;
                           });
    QWidget *prompt = window.findChild<QWidget *>(QStringLiteral("inlinePrompt"));
    QVERIFY(prompt != nullptr);
    QVERIFY(!prompt->isHidden());

    // 通知中心每秒 refresh 不能把已显示的确认条误隐藏（此前未登记 active）。
    noticeCenter->refresh();
    QVERIFY2(!prompt->isHidden(), "确认条必须在通知中心 refresh 后保持可见");

    QPushButton *cancel = nullptr;
    for (QPushButton *b : prompt->findChildren<QPushButton *>()) {
        if (b->text() == QStringLiteral("取消")) {
            cancel = b;
            break;
        }
    }
    QVERIFY(cancel != nullptr);
    cancel->click();
    QApplication::processEvents();
    QVERIFY(settled);
    QVERIFY(!accepted);
    QVERIFY(prompt->isHidden());
    noticeCenter->refresh();
    QVERIFY(prompt->isHidden());
}

void ShellSmokeTest::settingDialogAutoSaveFeedbackAndRestoreDefaults()
{
    ConfigData config;
    core::ConfigService settings;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    app::NotificationService notifications(&executor, nullptr, &config, &logBus);

    SettingDialog dialog(&notifications, &config, settings);
    dialog.setUp();
    dialog.show();
    QApplication::processEvents();

    QLabel *status = dialog.findChild<QLabel *>(QStringLiteral("settingsSaveStatus"));
    QVERIFY(status != nullptr);
    // “恢复本页默认值”已移除（失效场景：在删除页面后重建，候选页 lambda 解引用
    // 已销毁控件）；全局清除配置改为主窗口文件菜单的“清除配置”。
    QVERIFY(dialog.findChild<QPushButton *>(QStringLiteral("restoreDefaultsButton")) == nullptr);

    settings.setValue(core::kPaySettingActivePay, true);
    QApplication::processEvents();
    QVERIFY(status->text().contains(QStringLiteral("已自动保存")));
    QCOMPARE(settings.value(core::kPaySettingActivePay).toBool(), true);

    // 清除全部配置：磁盘键与活模型一并退回默认值。
    settings.clearAll();
    QApplication::processEvents();
    QVERIFY(!settings.contains(core::kPaySettingActivePay));
    QCOMPARE(settings.value(core::kPaySettingActivePay, false).toBool(), false);
}

// 「文件 → 清除配置」后退出时，closeEvent 的 saveUiState 不得再写回 UI 偏好，
// 否则用户按提示重启后这些键会带着旧值复活，表现为「清除配置不生效」。
// 这里用写观察者验证「清除之后退出不再写配置」，不依赖本机 QSettings 后端能否删键。
void ShellSmokeTest::clearConfigMenuStopsWritingUiPreferencesOnExit()
{
    ConfigData config;
    core::ConfigService configService;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    NetMetrics metrics;
    FakeSupportService support;
    FakeLoginService login;
    FakePayService pay;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;

    configService.setValue(core::kMainWindowGeometry, QByteArray("geom"));
    configService.setValue(core::kMainWindowAutoRefresh, true);
    configService.setValue(core::kMainWindowLogVisible, false);

    MainWindow window(&executor, &metrics, &logBus, &support, &login, &pay,
                      &query, &orderFlow, &config, configService, nullptr);
    window.show();

    QAction *clearAction = nullptr;
    for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
        for (QAction *a : menu->actions()) {
            if (a->text() == QStringLiteral("清除配置")) {
                clearAction = a;
            }
        }
    }
    QVERIFY(clearAction != nullptr);
    QVERIFY(clearAction->isEnabled());

    // 复用本文件既有的 activeModalWidget 点击模式：进入 box.exec() 事件循环后
    // 第一拍即命中确认框，避免按 topLevelWidgets/定时器轮询在 macOS 上错过时机。
    clickModalButtonByTextLater(QStringLiteral("清除配置"));
    QTimer watchdog;
    watchdog.setSingleShot(true);
    connect(&watchdog, &QTimer::timeout, []() {
        // 5 秒仍未关闭确认框时输出诊断并退出模态循环，防止 CI 拖到 QtTest 5 分钟超时。
        QStringList windows;
        for (QWidget *w : QApplication::topLevelWidgets()) {
            windows << QStringLiteral("%1/%2/%3/visible=%4")
                           .arg(w->metaObject()->className(), w->objectName(),
                                w->windowTitle())
                           .arg(w->isVisible());
        }
        qWarning().noquote() << "clear-config dialog watchdog:" << windows.join(" | ");
        if (QWidget *modal = QApplication::activeModalWidget()) {
            modal->close();
        }
    });
    watchdog.start(5000);
    clearAction->trigger();
    watchdog.stop();
    QApplication::processEvents();

    // 清除必须真正落盘：新开一个 Store 直接读磁盘，确认旧值已被删掉而不是只在内存里。
    {
        core::ConfigStore disk;
        disk.sync();
        QVERIFY2(!disk.contains(core::kMainWindowGeometry), "geometry still on disk after clear");
        QVERIFY2(!disk.contains(core::kMainWindowAutoRefresh), "autoRefresh still on disk after clear");
        QVERIFY2(!disk.contains(core::kMainWindowLogVisible), "logVisible still on disk after clear");
    }
    QCOMPARE(configService.value(core::kMainWindowAutoRefresh).toBool(), false);
    QCOMPARE(configService.value(core::kMainWindowAutoRefreshSeconds).toInt(), 15);

    // 模拟用户按提示直接退出：closeEvent 里的 saveUiState 不应再把 UI 偏好写回磁盘。
    // 设置页的去抖提交属于正常自动保存语义（提交的是控件当前值），不在本用例约束内。
    window.close();
    QApplication::processEvents();
    {
        core::ConfigStore diskAfterClose;
        diskAfterClose.sync();
        QVERIFY2(!diskAfterClose.contains(core::kMainWindowGeometry), "geometry resurrected on exit");
        QVERIFY2(!diskAfterClose.contains(core::kMainWindowAutoRefresh), "autoRefresh resurrected on exit");
        QVERIFY2(!diskAfterClose.contains(core::kMainWindowLogVisible), "logVisible resurrected on exit");
    }
}

void ShellSmokeTest::sellTimeDialogShowsStructuredSortableTable()
{
    ConfigData config;
    core::LogBus logBus;
    net::NetworkExecutor executor;
    FakeSaleTimeService saleTime;
    SellTimeQueryDialog dialog(&executor, &saleTime, &config);
    dialog.setStationCodeResolver([](const QString &) { return QStringLiteral("BXP"); });
    dialog.setQueryText(QStringLiteral("北京"));
    dialog.queryScName();

    core::SaleTimeStations stations;
    stations.codeToName.insert(QStringLiteral("BXP"), QStringLiteral("北京"));
    stations.codeToName.insert(QStringLiteral("VNP"), QStringLiteral("北京南"));
    dialog.queryScNameReply(1, stations);

    core::SaleTimeCatalog catalog;
    catalog.ok = true;
    catalog.saleTimeByStationCode.insert(QStringLiteral("BXP"), QStringLiteral("1200"));
    catalog.saleTimeByStationCode.insert(QStringLiteral("VNP"), QStringLiteral("1430"));
    dialog.queryAllCacheSaleTimeReply(1, catalog);

    auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("sellTimeResultTable"));
    QVERIFY(table != nullptr);
    QCOMPARE(table->rowCount(), 2);
    QCOMPARE(table->columnCount(), 3);
    QVERIFY(table->isSortingEnabled());
    QCOMPARE(table->item(0, 0)->text(), QStringLiteral("北京"));
    QCOMPARE(table->item(0, 1)->text(), QStringLiteral("12:00"));

    core::RelayTimeList relays;
    core::RelayTimeEntry relay;
    relay.fromStationCode = QStringLiteral("BXP");
    relay.toStationCode = QStringLiteral("BXP");
    relay.relayMinutes = 60;
    relays.entries.append(relay);
    dialog.queryLcTimeReply(1, relays);
    QVERIFY(table->item(0, 2)->text().contains(QStringLiteral("1小时0分钟")));

    auto *filter = dialog.findChild<QLineEdit *>(QStringLiteral("sellTimeResultFilter"));
    QVERIFY(filter != nullptr);
    filter->setText(QStringLiteral("北京南"));
    QCOMPARE(table->rowCount(), 2);
    QVERIFY(table->isRowHidden(0));
    QVERIFY(!table->isRowHidden(1));
}

int main(int argc, char *argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    }
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("12306-yunying-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_shell_smoke"));
    ShellSmokeTest testCase;
    return QTest::qExec(&testCase, argc, argv);
}

#include "tst_mainwindow_shell.moc"
