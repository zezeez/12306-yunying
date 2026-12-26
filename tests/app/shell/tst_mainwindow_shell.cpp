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
#include "app/presentation/traintablecontroller.h"
#include "app/shell/mainwindow.h"
#include "app/shell/mainwindow_parts.h"
#include "app/views/dialogs/logindialog.h"
#include "app/views/dialogs/settingdialog.h"
#include "app/views/dialogs/settings/candidatesettingspage.h"
#include "app/views/dialogs/settings/generalsettingspage.h"
#include "app/views/dialogs/settings/notifysettingspage.h"
#include "app/views/dialogs/settings/cdnsettingspage.h"
#include "app/presentation/analysismessages.h"
#include <QFormLayout>
#include <QGridLayout>
#include <QScrollArea>
#include <QGroupBox>
#include <QCheckBox>
#include <QDateEdit>
#include "app/services/notificationservice.h"
#include <QAbstractButton>
#include <QMessageBox>
#include <QTabWidget>
#include "app/views/flowview.h"
#include "app/views/widgets/logdock.h"
#include "app/views/widgets/querypanel.h"
#include "app/views/traintablecolumn.h"
#include "app/flows/flow_signals.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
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
    void downloadFile(const QString &) override {}
    void cancelDownload() override {}
    void sendWxNotify(const QString &, const QString &, quint64) override {}
    void queryWxNotifyStatus(const QString &, const QString &, quint64) override {}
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
    void refreshLinkBusyShowsToastAndHasLargerHitArea();
    void toastPaymentRetryLinkUsesPaymentAction();
    void sessionExpiredReportsSessionLossAndRestoresLoginButton();
    void versionDialogEscCloseAndEnterAllSettleFalse();
    void validationFailureKeepsNonEmptyResultTableRows();
    void historyDialogClearsOnlyAfterConfirmAndBatchLoads();
    void barChartShortLabelsMinimumSizeAndFullSummary();
    void logFilterOverlayMainClearConfirmAndHistoryExport();
    void moreButtonsAndCalendarIndicatorRenderArrows();
    void logBusLevelDrivesOnlyErrorFilter();
    void settingDialogEscPersistsGeometryAndLastTab();
    void paymentFailureAndAboutUseUserFacingText();
    void candidatePageLabelsHintsAndDuplicateRule();
    void settingsPagesGridAndRightAlignedFormLayouts();
    void paymentFailureUserTextChineseMapping();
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

        // 菜单与快捷键：Ctrl+F 聚焦出发站、F5 查询、Ctrl+Enter 抢票。
        QAction *focusFrom = findActionByShortcut(&window, QKeySequence(Qt::CTRL | Qt::Key_F));
        QVERIFY(focusFrom != nullptr);
        QVERIFY(focusFrom->text().contains(QStringLiteral("聚焦出发站")));
        QVERIFY(findActionByShortcut(&window, QKeySequence(Qt::Key_F5)) != nullptr);
        QVERIFY(findActionByShortcut(&window, QKeySequence(Qt::CTRL | Qt::Key_Return)) != nullptr);

        window.show();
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
    QCOMPARE(label.pos(), expectedPos());
    QVERIFY(label.y() > host.height() / 2);
    QVERIFY(label.y() + label.height() <= host.height());

    // 窄窗 + 长文案换行：relocate 后仍在宿主底部且水平居中。
    host.resize(420, 480);
    presenter.relocate();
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

    // 生产启动时 SessionFlow::setUp() 会先初始化登录弹窗控件；这里补齐同样的前置步骤。
    LoginDialog *loginDialog = window.findChild<LoginDialog *>();
    QVERIFY(loginDialog != nullptr);
    loginDialog->setUp();

    // 模拟已登录成功：SessionFlow 切登录按钮为“注销”。
    emit login.loginSucceeded();
    QTRY_VERIFY_WITH_TIMEOUT(hasButtonWithText(&window, QStringLiteral("注销")), 3000);

    // L49：乘车人查询发现 sessionExpired -> AppController 停抓票并向网络线程投递 reportSessionLost。
    emit query.sessionExpired();
    QTRY_COMPARE_WITH_TIMEOUT(login.sessionLostCalls, 1, 3000);

    // LoginClient::reportSessionLost 随后发出 loginStateLost -> 界面切回“登录”而非停在“注销”。
    emit login.loginStateLost();
    QTRY_VERIFY_WITH_TIMEOUT(!hasButtonWithText(&window, QStringLiteral("注销"))
                             && hasButtonWithText(&window, QStringLiteral("登录")), 3000);

    window.hide();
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

    // L70：手动查询把站名改成非法值 -> 校验失败但表格保留上一轮非空结果。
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
    const QStringList lines = summary->text().split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 12);
    QVERIFY(lines.at(0).startsWith(QStringLiteral("现在：提交")));
    QVERIFY(lines.at(1).startsWith(QStringLiteral("1 小时前：提交")));
    QVERIFY(lines.at(11).startsWith(QStringLiteral("11 小时前：提交")));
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

    // L48：真实错误文案不含“失败/错误/异常/超时”四个词，靠 LogBus 级别命中。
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

        // L78：Esc 走 reject()→done()，不触发 closeEvent，也必须落盘几何与页签。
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

    // L67：快捷键用 QKeySequence 规范化，菜单省略号统一为 …，不再混用三个半角点。
    QAction *quitAction = findActionByShortcut(&window, QKeySequence(Qt::CTRL | Qt::Key_Q));
    QVERIFY(quitAction != nullptr);
    const QList<QAction *> menuActions = window.findChildren<QAction *>();
    QVERIFY(menuActions.size() > 5);
    for (QAction *a : menuActions) {
        QVERIFY2(!a->text().contains(QStringLiteral("...")), qPrintable(a->text()));
    }

    // L75：关于对话框文案与 GPL-3.0 一致、无字面 && / 半角句号，mailto 可点击。
    bool aboutChecked = false;
    QTimer timer;
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, &window, [&window, &aboutChecked]() {
        for (QWidget *w : QApplication::topLevelWidgets()) {
            QMessageBox *box = qobject_cast<QMessageBox *>(w);
            if (box == nullptr || !box->isVisible()) {
                continue;
            }
            QLabel *label = box->findChild<QLabel *>(QStringLiteral("qt_msgbox_label"));
            if (label != nullptr) {
                const QString html = label->text();
                aboutChecked = html.contains(QStringLiteral("mailto:gethelp@88.com"))
                               && html.contains(QStringLiteral("GPL-3.0"))
                               && html.contains(QStringLiteral("获取帮助与问题反馈"))
                               && !html.contains(QStringLiteral("&&"))
                               && !html.contains(QStringLiteral("仅限于个人使用"))
                               && !html.contains(QStringLiteral("使用."));
                QVERIFY(label->openExternalLinks());
            }
            box->close();
        }
    });
    timer.start(50);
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
        QCheckBox *allCb = root->findChild<QCheckBox *>(QStringLiteral("trainTypeAllCb"));
        QVERIFY(allCb != nullptr);
        QGridLayout *grid = nullptr;
        for (QGridLayout *g : root->findChildren<QGridLayout *>()) {
            if (g->indexOf(allCb) >= 0) {
                grid = g;
            }
        }
        QVERIFY(grid != nullptr && grid->rowCount() >= 3);
        int row = -1, col = -1, rspan = 0, cspan = 0;
        grid->getItemPosition(grid->indexOf(allCb), &row, &col, &rspan, &cspan);
        QCOMPARE(row, 0);
        QCOMPARE(col, 0);
        // 窄宽（640px）下车型网格不发生横向重叠。
        root->resize(640, 500);
        grid->activate();
        QCheckBox *other = nullptr;
        for (QCheckBox *cb : root->findChildren<QCheckBox *>()) {
            if (cb != allCb && grid->indexOf(cb) >= 0) {
                if (!other || cb->mapTo(root, QPoint(0, 0)).x() > other->mapTo(root, QPoint(0, 0)).x()) {
                    other = cb;
                }
            }
        }
        QVERIFY(other != nullptr);
        QVERIFY(other->mapTo(root, QPoint(0, 0)).x() >= allCb->mapTo(root, QPoint(0, 0)).x());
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
