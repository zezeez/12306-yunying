#include <QtTest>

#include <QApplication>
#include <QAction>
#include <QDockWidget>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QWidget>

#include "app/presentation/traintablecontroller.h"
#include "app/shell/mainwindow.h"
#include "app/shell/mainwindow_parts.h"
#include "app/views/dialogs/logindialog.h"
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
