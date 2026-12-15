#include "fakes.h"

#include "app/controllers/queryrequestbuilder.h"
#include "app/controllers/querysessioncontroller.h"
#include "app/flows/sessionflow.h"
#include "app/flows/stopstationflow.h"
#include "app/flows/updateflow.h"
#include "app/presentation/grabcontroller.h"
#include "app/presentation/querypresenter.h"
#include "app/services/upgradelauncher.h"
#include "app/state/selectionmodel.h"
#include "app/state/upgradestatemachine.h"
#include "core/config/configdata.h"
#include "core/log/log_bus.h"
#include "core/protocol/stopstation.h"
#include "core/protocol/updateinfo.h"
#include "core/selection/selection_context.h"
#include "net/transport/networkexecutor.h"

#include <QDate>
#include <QTest>

// 这里的每个 flow 都只接了假 service / 假 view：进程里没有 QWidget，
// 验证的是状态迁移与"意图信号是否按预期发出"，不是控件渲染。
class FlowTest : public QObject
{
    Q_OBJECT

private slots:
    void sessionStateTransitions();
    void sessionLogoutNeedsConfirmationWhileGrabbing();
    void grabWaitsForViewConfirmation();
    void grabStopNeedsNoConfirmation();
    void grabPendingIsDistinctFromGrabbing();
    void pendingFixedTimeProbesLoginBeforeGrabbing();
    void loginProbeRejectionLeavesWaitingLogin();   // A3
    void loginProbeFailureLeavesWaitingLogin();      // F29
    void loginProbeTimeoutLeavesWaitingLogin();      // A3
    void stopStationFlowOnlyEmitsIntent();
    void updateFlowDefersDownloadToConfirmation();
    void updateFlowRejectsBadManifest();
    void updateFlowRejectsInvalidVersion();
    void upgradeStateMachineIsClosedLoop();
    void selectionSnapshotIsSingleSource();
    void queryGenerationDropsStaleReply();
    void querySettledFiresForEmptyAndAcceptedResults();
    void candidateSuccessInMixedModeStillProcessesQueryResult();
    void wantCandidateAnalysisStopsAfterCandidateSucceeded();
    void querySessionControllerOwnsGeneration();
    void querySessionClaimsAndNotifies();
    // A1：请求组装是纯函数，不依赖 QWidget。
    void queryRequestBuilderFreezesConfigAndSelection();
    void upgradeLauncherStartsDetached();
};

void FlowTest::sessionStateTransitions()
{
    FakeLoginService login;
    net::NetworkExecutor executor;
    app::SessionFlow flow(&executor, &login);

    bool setUpSeen = false;
    int lastPageVisibility = -1;
    connect(&flow, &app::SessionFlow::loginPageSetUpRequested, &flow, [&setUpSeen]() {
        setUpSeen = true;
    });
    connect(&flow, &app::SessionFlow::loginPageVisibilityRequested, &flow,
            [&lastPageVisibility](bool show) { lastPageVisibility = show ? 1 : 0; });

    flow.setUp();
    QVERIFY(setUpSeen);

    flow.onLoginSucceeded();
    QCOMPARE(lastPageVisibility, 0);
    QCOMPARE(login.logoutCalls, 0);

    flow.onLoginExpired();
    QCOMPARE(lastPageVisibility, 1);
}

void FlowTest::sessionLogoutNeedsConfirmationWhileGrabbing()
{
    FakeLoginService login;
    net::NetworkExecutor executor;
    app::SessionFlow flow(&executor, &login);

    int confirmations = 0;
    FlowConfirmation answer;
    connect(&flow, &app::SessionFlow::confirmationRequested, &flow,
            [&confirmations, &answer](const QString &, const QString &, FlowPromptStyle style,
                                      const FlowConfirmation &onYes) {
                ++confirmations;
                QCOMPARE(style, FlowPromptStyle::Warning);
                answer = onYes;
            });

    flow.logout();
    QCOMPARE(confirmations, 0);
    QCOMPARE(login.logoutCalls, 1);

    flow.setGrabActiveChecker([]() { return true; });
    flow.logout();
    QCOMPARE(confirmations, 1);
    QCOMPARE(login.logoutCalls, 1);
    answer(false);
    QCOMPARE(login.logoutCalls, 1);
    answer(true);
    QCOMPARE(login.logoutCalls, 2);
}

void FlowTest::grabWaitsForViewConfirmation()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.userConfig.tourDate = QStringLiteral("2026-12-04");

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    selection.setTrains({core::TrainIdentifyKey(QStringLiteral("G1"),
                                         QStringLiteral("北京南"),
                                         QStringLiteral("上海虹桥"))},
                      {core::TrainIdentifyKey(QStringLiteral("G1"),
                                         QStringLiteral("北京南"),
                                         QStringLiteral("上海虹桥"))});

    FakeLoginService login;
    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &login, &order, &config, &selection, nullptr);

    int confirmations = 0;
    FlowConfirmation answer;
    int stateChanges = 0;
    bool lastActive = false;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&confirmations, &answer](const QString &, const QString &, FlowPromptStyle style,
                                      const FlowConfirmation &onYes) {
                ++confirmations;
                QCOMPARE(style, FlowPromptStyle::Question);
                answer = onYes;
            });
    connect(&grab, &app::GrabController::grabStateChanged, &grab,
            [&stateChanges, &lastActive](bool active) {
                ++stateChanges;
                lastActive = active;
            });

    grab.toggle();
    QCOMPARE(confirmations, 1);
    QCOMPARE(stateChanges, 0);
    QCOMPARE(order.snapshotCalls, 0);

    answer(false);
    QCOMPARE(stateChanges, 0);
    QVERIFY(!grab.isGrabbing());

    grab.toggle();
    QCOMPARE(confirmations, 2);
    answer(true);
    // 普通启动也要先等登录探测回包，确认已登录才进入抓票。
    QCOMPARE(grab.state(), app::GrabState::WaitingLogin);
    QTRY_COMPARE(login.loginConfCalls, 1);
    login.emitLoginConf(true);
    QCOMPARE(stateChanges, 1);
    QVERIFY(lastActive);
    QVERIFY(grab.isGrabbing());
    QCOMPARE(order.snapshotCalls, 1);
}

void FlowTest::grabStopNeedsNoConfirmation()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    selection.setTrains({core::TrainIdentifyKey(QStringLiteral("G1"),
                                         QStringLiteral("北京南"),
                                         QStringLiteral("上海虹桥"))},
                      {core::TrainIdentifyKey(QStringLiteral("G1"),
                                         QStringLiteral("北京南"),
                                         QStringLiteral("上海虹桥"))});

    FakeLoginService login;
    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &login, &order, &config, &selection, nullptr);

    int confirmations = 0;
    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&confirmations, &answer](const QString &, const QString &, FlowPromptStyle,
                                      const FlowConfirmation &onYes) {
                ++confirmations;
                answer = onYes;
            });

    grab.toggle();
    QCOMPARE(confirmations, 1);
    answer(true);
    login.emitLoginConf(true);
    QVERIFY(grab.isGrabbing());

    grab.toggle();
    QCOMPARE(confirmations, 1);
    QVERIFY(!grab.isGrabbing());
    QCOMPARE(order.stopCalls, 1);
}

// 定时抢票的排队态必须与「正在抓票」分开：排队时还没开始刷票，
// 但已经进入抓票流程（界面据此禁用/放开查询条件）。
//
// 旧实现用一个 bool 同时表示这两件事，后台维护避让定时器直接调 toggle()，
// 于是后台 tick 获得了「从停止翻成启动」的能力。
void FlowTest::grabPendingIsDistinctFromGrabbing()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.grabSetting.fixedTimeGrab = true;
    // 触发时间取「今天 23:59:59」：一定在未来（除非正好跑在当天最后一秒）。
    config.grabSetting.grabTicketDate = QDate::currentDate().toString(QStringLiteral("MM-dd"));
    config.grabSetting.grabTicketHour = 23;
    config.grabSetting.grabTicketMinute = 59;
    config.grabSetting.grabTicketSecond = 59;

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains(QList<core::TrainIdentifyKey>{train}, QSet<core::TrainIdentifyKey>{train});

    FakeLoginService login;
    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &login, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });

    grab.toggle();
    QCOMPARE(grab.state(), app::GrabState::Idle);
    answer(true);

    QCOMPARE(grab.state(), app::GrabState::Pending);
    QVERIFY(!grab.isGrabbing());
    QVERIFY(grab.isPending());
    QVERIFY(grab.isActive());
    // 还没开始刷票，不该把选择快照投出去。
    QCOMPARE(order.snapshotCalls, 0);

    // 幂等：已经在排队，再调 start 不会翻成抓票中。
    grab.startGrab();
    QCOMPARE(grab.state(), app::GrabState::Pending);

    // 停止：撤掉排队，回到空闲；不会去停网络流程（还没开始过）。
    grab.stopGrab();
    QCOMPARE(grab.state(), app::GrabState::Idle);
    QVERIFY(!grab.isActive());
    QCOMPARE(order.stopCalls, 0);
}

// H5：定时抢票到点不能跳过登录探测。旧实现直接 enterGrabMode()，
// 未登录时第一个查询拿到 sessionExpired，用户看到的是"到点什么都没发生"。
void FlowTest::pendingFixedTimeProbesLoginBeforeGrabbing()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.grabSetting.fixedTimeGrab = true;
    const QDateTime trigger = QDateTime::currentDateTime().addSecs(2);
    config.grabSetting.grabTicketDate = trigger.toString(QStringLiteral("MM-dd"));
    config.grabSetting.grabTicketHour = trigger.time().hour();
    config.grabSetting.grabTicketMinute = trigger.time().minute();
    config.grabSetting.grabTicketSecond = trigger.time().second();

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains(QList<core::TrainIdentifyKey>{train}, QSet<core::TrainIdentifyKey>{train});

    FakeLoginService login;
    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &login, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int loginRequired = 0;
    connect(&grab, &app::GrabController::loginRequired, &grab,
            [&loginRequired]() { ++loginRequired; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::Pending);
    QCOMPARE(login.loginConfCalls, 0);
    QCOMPARE(order.snapshotCalls, 0);

    // 到点后先探测登录：状态是 WaitingLogin，还没开始轮询。
    QTRY_COMPARE_WITH_TIMEOUT(login.loginConfCalls, 1, 6000);
    QCOMPARE(grab.state(), app::GrabState::WaitingLogin);
    QVERIFY(!grab.isGrabbing());
    QCOMPARE(order.snapshotCalls, 0);

    // 未登录是显式终态：明确提示，不进入抓票，不会自己重试。
    login.emitLoginConf(false);
    QCOMPARE(grab.state(), app::GrabState::Idle);
    QVERIFY(!grab.isActive());
    QCOMPARE(loginRequired, 1);
    QCOMPARE(order.snapshotCalls, 0);
}

void FlowTest::loginProbeRejectionLeavesWaitingLogin()
{
    // A3：登录状态机拒绝探测入口时，抢票必须立即脱离 WaitingLogin，
    // 而不是永远停在"正在检查登录状态"。
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.userConfig.tourDate = QStringLiteral("2026-12-04");

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains({train}, {train});

    FakeLoginService login;
    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &login, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int loginRequired = 0;
    connect(&grab, &app::GrabController::loginRequired, &grab,
            [&loginRequired]() { ++loginRequired; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::WaitingLogin);
    QTRY_COMPARE(login.loginConfCalls, 1);

    login.emitLoginProbeRejected();
    QCOMPARE(grab.state(), app::GrabState::Idle);
    QVERIFY(!grab.isActive());
    QCOMPARE(loginRequired, 1);
    QCOMPARE(order.snapshotCalls, 0);
}

void FlowTest::loginProbeFailureLeavesWaitingLogin()
{
    // F29：探测失败（HTTP/空数据）不是"未登录"，但必须像拒绝/超时一样脱离
    // WaitingLogin；否则界面会一直停在"正在检查登录状态"。
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.userConfig.tourDate = QStringLiteral("2026-12-04");

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains({train}, {train});

    FakeLoginService login;
    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &login, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int loginRequired = 0;
    connect(&grab, &app::GrabController::loginRequired, &grab,
            [&loginRequired]() { ++loginRequired; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::WaitingLogin);
    QTRY_COMPARE(login.loginConfCalls, 1);

    login.emitLoginProbeFailed(QStringLiteral("探测超时"));
    QCOMPARE(grab.state(), app::GrabState::Idle);
    QVERIFY(!grab.isActive());
    QCOMPARE(loginRequired, 1);
    QCOMPARE(order.snapshotCalls, 0);
}

void FlowTest::loginProbeTimeoutLeavesWaitingLogin()
{
    // A3：探测请求丢失 / 回包不到达时，10s 看门狗（测试缩短）必须脱离 WaitingLogin。
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.userConfig.tourDate = QStringLiteral("2026-12-04");

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains({train}, {train});

    FakeLoginService login;
    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &login, &order, &config, &selection, nullptr);
    grab.setLoginProbeTimeoutMs(60);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int loginRequired = 0;
    connect(&grab, &app::GrabController::loginRequired, &grab,
            [&loginRequired]() { ++loginRequired; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::WaitingLogin);
    QTRY_COMPARE(login.loginConfCalls, 1);

    // 不回包：看门狗触发后回到 Idle。
    QTRY_COMPARE_WITH_TIMEOUT(grab.state(), app::GrabState::Idle, 2000);
    QVERIFY(!grab.isActive());
    QCOMPARE(loginRequired, 1);
    QCOMPARE(order.snapshotCalls, 0);

    // 超时后迟到的回包不得重新推进状态。
    login.emitLoginConf(true);
    QCOMPARE(grab.state(), app::GrabState::Idle);
}

void FlowTest::stopStationFlowOnlyEmitsIntent()
{
    ConfigData config;
    config.userConfig.tourDate = QStringLiteral("2026-12-04");
    FakeQueryService query;
    net::NetworkExecutor executor;
    app::StopStationFlow flow(&executor, &query, &config);

    QStringList selection;
    flow.setSelectionReader([&selection]() { return selection; });
    flow.querySelected();
    QCOMPARE(query.stopStationCalls, 0);

    selection = {QStringLiteral("G1"), QStringLiteral("VNP"), QStringLiteral("VNP")};
    flow.querySelected();
    QCOMPARE(query.stopStationCalls, 1);
    QCOMPARE(query.lastArgs.size(), 4);
    QCOMPARE(query.lastArgs.last(), QStringLiteral("2026-12-04"));
    QCOMPARE(query.lastType, EQUERYSTOPSTATIONSHOW);

    QString title;
    core::StopStationTable payload;
    int results = 0;
    connect(&flow, &app::StopStationFlow::stopStationResultReady, &flow,
            [&title, &payload, &results](const QString &t, const core::StopStationTable &data) {
                ++results;
                title = t;
                payload = data;
            });
    // 载荷是 core 的值类型：流程只判断有没有行，然后把表原样交出去。
    core::StopStationTable table;
    core::StopStationRow row;
    row.stationName = QStringLiteral("北京南");
    table.rows.append(row);
    flow.show(table);
    QCOMPARE(results, 1);
    QCOMPARE(title, QStringLiteral("停靠站信息"));
    QCOMPARE(payload.rows.size(), 1);
    QCOMPARE(payload.rows.at(0).stationName, QStringLiteral("北京南"));

    // 空表：不发意图（界面不该弹一个空表格）。
    results = 0;
    flow.show(core::StopStationTable());
    QCOMPARE(results, 0);
}

void FlowTest::updateFlowDefersDownloadToConfirmation()
{
    FakeUpgradeController upgrade;
    app::UpdateFlow flow(&upgrade);
    QCOMPARE(upgrade.wireCalls, 1);

    int confirmations = 0;
    FlowConfirmation answer;
    connect(&flow, &app::UpdateFlow::confirmationRequested, &flow,
            [&confirmations, &answer](const QString &, const QString &, FlowPromptStyle style,
                                      const FlowConfirmation &onYes) {
                ++confirmations;
                QCOMPARE(style, FlowPromptStyle::VersionInfo);
                answer = onYes;
            });

    core::UpdateInfo info;
    info.status = core::UpdateStatus::Available;
    info.signatureValid = true;
    info.version = QStringLiteral("6.12.2");
    info.downloadUrl = QStringLiteral("https://example.com/update.7z");
    info.sha256 = QStringLiteral("abc123");
    info.changeLog = QStringLiteral("fixes");
    flow.showUpdateInfo(info);
    QCOMPARE(upgrade.newVersion, QStringLiteral("6.12.2"));
    QCOMPARE(upgrade.sha256, QStringLiteral("abc123"));
    QCOMPARE(confirmations, 1);
    QCOMPARE(upgrade.prepareCalls, 0);

    answer(false);
    QCOMPARE(upgrade.prepareCalls, 0);
    answer(true);
    QCOMPARE(upgrade.prepareCalls, 1);

    int errors = 0;
    connect(&flow, &app::UpdateFlow::errorOccurred, &flow,
            [&errors](const QString &, const QString &) { ++errors; });
    core::UpdateInfo failed;
    failed.status = core::UpdateStatus::Failed;
    failed.errorText = QStringLiteral("boom");
    flow.showUpdateInfo(failed);
    QCOMPARE(errors, 1);
}

// 清单没过校验就不该提示用户更新，更不该下载；
// 被重放的旧版本清单同样不装（版本回滚保护）。
void FlowTest::updateFlowRejectsBadManifest()
{
    FakeUpgradeController upgrade;
    app::UpdateFlow flow(&upgrade);

    int confirmations = 0;
    connect(&flow, &app::UpdateFlow::confirmationRequested, &flow,
            [&confirmations](const QString &, const QString &, FlowPromptStyle,
                             const FlowConfirmation &) { ++confirmations; });
    int errors = 0;
    connect(&flow, &app::UpdateFlow::errorOccurred, &flow,
            [&errors](const QString &, const QString &) { ++errors; });

    core::UpdateInfo info;
    info.status = core::UpdateStatus::Available;
    info.signatureValid = true;
    info.version = QStringLiteral("6.12.2");
    info.downloadUrl = QStringLiteral("https://example.com/update.7z");
    info.sha256 = QStringLiteral("abc123");
    info.changeLog = QStringLiteral("fixes");

    // 清单没过校验：地址不在白名单/缺摘要/明文传输，都会落到这里。
    upgrade.manifestOk = false;
    flow.showUpdateInfo(info);
    QCOMPARE(upgrade.manifestChecks, 1);
    QCOMPARE(confirmations, 0);
    QCOMPARE(errors, 1);
    QCOMPARE(upgrade.prepareCalls, 0);

    // 版本低于当前版本：被重放的旧清单不装。
    upgrade.manifestOk = true;
    core::UpdateInfo old = info;
    old.version = QStringLiteral("0.0.1");
    flow.showUpdateInfo(old);
    QCOMPARE(confirmations, 0);
    QCOMPARE(errors, 2);
    QCOMPARE(upgrade.prepareCalls, 0);

    // 未签名 / 签名无效的清单：连提示都不提示，更不会去下载。
    // 签名检查在清单静态校验之前，所以 manifestChecks 不再增加。
    core::UpdateInfo unsignedInfo = info;
    unsignedInfo.signatureValid = false;
    flow.showUpdateInfo(unsignedInfo);
    QCOMPARE(confirmations, 0);
    QCOMPARE(errors, 3);
    QCOMPARE(upgrade.manifestChecks, 1);
    QCOMPARE(upgrade.prepareCalls, 0);
    QVERIFY(upgrade.newVersion.isEmpty());
}

// 版本号是路径材料：解析层判过还不算，流程入口自己也拒绝非法版本。
void FlowTest::updateFlowRejectsInvalidVersion()
{
    FakeUpgradeController upgrade;
    app::UpdateFlow flow(&upgrade);

    int confirmations = 0;
    connect(&flow, &app::UpdateFlow::confirmationRequested, &flow,
            [&confirmations](const QString &, const QString &, FlowPromptStyle,
                             const FlowConfirmation &) { ++confirmations; });
    int errors = 0;
    connect(&flow, &app::UpdateFlow::errorOccurred, &flow,
            [&errors](const QString &, const QString &) { ++errors; });

    core::UpdateInfo info;
    info.status = core::UpdateStatus::Available;
    info.signatureValid = true;
    info.version = QStringLiteral("x/../../evil");
    info.versionValid = false;
    info.downloadUrl = QStringLiteral("https://example.com/update.7z");
    info.sha256 = QStringLiteral("abc123");
    flow.showUpdateInfo(info);

    QCOMPARE(errors, 1);
    QCOMPARE(confirmations, 0);
    QCOMPARE(upgrade.manifestChecks, 0);
    QVERIFY(upgrade.newVersion.isEmpty());
    QVERIFY(upgrade.url.isEmpty());
    QCOMPARE(upgrade.prepareCalls, 0);
}

// H3：取消/失败必须是终态，终态之后还要能直接重试；每个异步回调在推进前
// 都要先过状态守卫，否则一次失败就会把界面永久卡死。
void FlowTest::upgradeStateMachineIsClosedLoop()
{
    app::UpgradeStateMachine machine;
    QCOMPARE(machine.state(), app::UpgradeState::Idle);

    QVERIFY(machine.beginDownload());
    QVERIFY(!machine.beginDownload()); // 重复确认不得重入
    QVERIFY(machine.beginVerifying());
    QVERIFY(machine.beginInstalling());
    QVERIFY(machine.cancel());
    QVERIFY(machine.isTerminal());
    QVERIFY(!machine.beginVerifying());
    QVERIFY(!machine.beginInstalling());
    QVERIFY(!machine.fail());          // 终态不能被迟到回调改成失败

    // 终止后可直接开始下一轮，不需要重启程序。
    QVERIFY(machine.beginDownload());
    QVERIFY(machine.fail());
    QCOMPARE(machine.state(), app::UpgradeState::Failed);
    QVERIFY(machine.beginDownload());
    QVERIFY(machine.finish());
    QCOMPARE(machine.state(), app::UpgradeState::Idle);
}

// H4：座位/铺位与车次号映射纳入唯一快照；换查询条件一次性清空并广播，
// 不再依赖对话框的列表计数信号（那个信号只清了左侧，右侧还留着旧车次）。
void FlowTest::selectionSnapshotIsSingleSource()
{
    SelectionModel model;
    int changes = 0;
    connect(&model, &SelectionModel::selectionChanged, &model, [&changes]() { ++changes; });

    core::TrainChoice choice;
    choice.code = QStringLiteral("T109");
    choice.from = QStringLiteral("北京");
    choice.to = QStringLiteral("上海");
    choice.startTime = QStringLiteral("20:00");
    choice.arriveTime = QStringLiteral("11:00");
    choice.duration = QStringLiteral("15:00");
    choice.trainNo = QStringLiteral("24000000T109");

    model.beginBatch();
    model.addKnownTrain(choice);
    model.selectTrains({choice.label()});
    QCOMPARE(changes, 0); // 批量期间不逐条广播
    model.endBatch();
    QCOMPARE(changes, 1);

    app::SeatChoice seat;
    seat.seats = QStringLiteral("1A");
    seat.bedLow = 2;
    model.setSeatChoice(QLatin1Char('M'), seat);

    const SelectionSnapshot before = model.snapshot();
    QVERIFY(before.knownTrains.contains(choice.label()));
    QVERIFY(before.trainSet.contains(choice.label()));
    QCOMPARE(before.trainNoMap.value(QStringLiteral("T109")), choice.trainNo);
    QCOMPARE(model.seatChoice(QLatin1Char('M')).seats, QStringLiteral("1A"));

    model.clearForNewQuery();
    QCOMPARE(changes, 3);
    const SelectionSnapshot after = model.snapshot();
    QVERIFY(after.trains.isEmpty());
    QVERIFY(after.trainSet.isEmpty());
    QVERIFY(after.knownTrains.isEmpty());
    QVERIFY(after.trainNoMap.isEmpty());
    // 乘车人、席别与选座属于用户选择，不随查询条件清空。
    QCOMPARE(after.seatChoices.value(QLatin1Char('M')).bedLow, 2);
    // 幂等：重复清空不再广播。
    model.clearForNewQuery();
    QCOMPARE(changes, 3);
}

void FlowTest::queryGenerationDropsStaleReply()
{
    // 回归 RTT > 查询节拍的活锁：界面只在占位成功后推进代次，被单飞丢弃的
    // 请求不得抬高代次；否则真正回来的结果会被下一拍作废，rowsReady 永不触发。
    net::NetworkExecutor executor;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;
    ConfigData config;
    core::LogBus bus;
    SelectionModel selection;
    app::QueryPresenter presenter(&executor, &query, &orderFlow, &config, &selection, &bus);

    int rowsReadyCount = 0;
    connect(&presenter, &app::QueryPresenter::rowsReady, &presenter,
            [&rowsReadyCount](const core::TicketQueryResult &) { ++rowsReadyCount; });

    core::analysis::TicketQueryAnalysis reply;
    // 先构造一份非空结果：空结果走 clearRowsRequested 分支，不能验证代次放行。
    QStringList row;
    row << QStringLiteral("secretStr") << QStringLiteral("T109")
        << QStringLiteral("北京") << QStringLiteral("上海")
        << QStringLiteral("2026-12-08") << QStringLiteral("20:00")
        << QStringLiteral("11:00") << QStringLiteral("15:00");
    reply.result.trains << row;
    reply.availableTrain << row;

    // t=1.0 发起 Q1(gen=1)，占位成功 → 代次推进到 1。
    presenter.setAnalysisGeneration(1);

    // t=2.0 的 Q2 被网络侧单飞丢弃，界面没有推进代次。
    // 若这里误把代次推到 2，下面的 Q1 回包就会被当作过期结果丢掉。

    // t=2.5 Q1 回包(gen=1) 必须被接受：这正是原缺陷里会被误杀的那一份。
    reply.generation = 1;
    presenter.onTicketAnalysisReady(reply);
    QCOMPARE(rowsReadyCount, 1);

    // t=3.0 发起 Q3(gen=3) 并推进代次；t=4.0 的 Q4 被丢弃不推进。
    presenter.setAnalysisGeneration(3);

    // t=3.5 Q1 的迟到副本(gen=1) 必须被丢弃。
    reply.generation = 1;
    presenter.onTicketAnalysisReady(reply);
    QCOMPARE(rowsReadyCount, 1);

    // t=4.5 Q3 回包(gen=3) 必须被接受。
    reply.generation = 3;
    presenter.onTicketAnalysisReady(reply);
    QCOMPARE(rowsReadyCount, 2);
}

void FlowTest::querySettledFiresForEmptyAndAcceptedResults()
{
    // 评审 H4：零结果查询也必须发出终态事实，界面才能清忙态/停看门狗，
    // 否则每轮零结果都会卡到 15s 看门狗误报超时。迟到回包不得发终态。
    net::NetworkExecutor executor;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;
    ConfigData config;
    core::LogBus bus;
    SelectionModel selection;
    app::QueryPresenter presenter(&executor, &query, &orderFlow, &config, &selection, &bus);

    int settled = 0;
    int cleared = 0;
    connect(&presenter, &app::QueryPresenter::querySettled, &presenter, [&settled]() { ++settled; });
    connect(&presenter, &app::QueryPresenter::clearRowsRequested, &presenter,
            [&cleared]() { ++cleared; });

    presenter.setAnalysisGeneration(1);

    // 零结果：走 clearRowsRequested 分支，但仍必须发一次终态。
    core::analysis::TicketQueryAnalysis empty;
    empty.generation = 1;
    presenter.onTicketAnalysisReady(empty);
    QCOMPARE(cleared, 1);
    QCOMPARE(settled, 1);

    // 迟到回包（代次已被零结果推进到 2）不得再发终态。
    core::analysis::TicketQueryAnalysis stale;
    stale.generation = 1;
    presenter.onTicketAnalysisReady(stale);
    QCOMPARE(settled, 1);

    // 非空结果：rowsReady 之外仍发一次终态。
    QStringList row;
    row << QStringLiteral("secretStr") << QStringLiteral("T109")
        << QStringLiteral("北京") << QStringLiteral("上海")
        << QStringLiteral("2026-12-08") << QStringLiteral("20:00")
        << QStringLiteral("11:00") << QStringLiteral("15:00");
    core::analysis::TicketQueryAnalysis full;
    full.generation = 2;
    full.result.trains << row;
    full.availableTrain << row;
    presenter.onTicketAnalysisReady(full);
    QCOMPARE(settled, 2);
}

void FlowTest::candidateSuccessInMixedModeStillProcessesQueryResult()
{
    // 混合模式（"只候补不购票"未勾）：候补成功不是终态，后续查询结果仍要
    // 正常下单、正常打日志。只有订单成功或"只候补"模式候补成功才是终态，
    // 才在 onTicketAnalysisReady 里提前收尾（曾在这里误拦截，导致成功后空转刷票）。
    net::NetworkExecutor executor;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;
    ConfigData config;
    core::LogBus bus;
    SelectionModel selection;
    app::QueryPresenter presenter(&executor, &query, &orderFlow, &config, &selection, &bus);

    int rowsReady = 0;
    int logLines = 0;
    connect(&presenter, &app::QueryPresenter::rowsReady, &presenter, [&rowsReady]() { ++rowsReady; });
    connect(&bus, &core::LogBus::messageLogged, &presenter, [&logLines]() { ++logLines; });

    // 一份非空、可预订的查询结果。
    QStringList row;
    row << QStringLiteral("secretStr") << QStringLiteral("T109")
        << QStringLiteral("北京") << QStringLiteral("上海")
        << QStringLiteral("2026-12-08") << QStringLiteral("20:00")
        << QStringLiteral("11:00") << QStringLiteral("15:00");
    const auto makeAnalysis = [&row](quint64 generation, bool onlyCandidate) {
        core::analysis::TicketQueryAnalysis a;
        a.generation = generation;
        a.grabMode = true;
        a.onlyCandidate = onlyCandidate;
        a.result.trains << row;
        a.availableTrain << row;
        return a;
    };

    // 候补已成功 + 混合模式：必须继续处理结果（rowsReady + 查询日志）。
    orderFlow.candidateStateValue = core::orderflow::CandidateFlowSucceeded;
    presenter.setAnalysisGeneration(1);
    presenter.onTicketAnalysisReady(makeAnalysis(1, false));
    QCOMPARE(rowsReady, 1);
    QVERIFY(logLines > 0);

    // 候补已成功 + 只候补模式：终态，提前收尾，不再处理结果。
    const int rowsBefore = rowsReady;
    const int logsBefore = logLines;
    presenter.onTicketAnalysisReady(makeAnalysis(2, true));
    QCOMPARE(rowsReady, rowsBefore);
    QCOMPARE(logLines, logsBefore);
}

void FlowTest::wantCandidateAnalysisStopsAfterCandidateSucceeded()
{
    // 候补开关关：无论是否成功都不分析候补。
    QVERIFY(!core::analysis::wantCandidateAnalysis(false, false));
    QVERIFY(!core::analysis::wantCandidateAnalysis(false, true));
    // 候补开关开、本次会话未兑现：照常分析候补。
    QVERIFY(core::analysis::wantCandidateAnalysis(true, false));
    // 候补开关开、但本次会话已兑现：关闭候补分析，杜绝重复下候补单。
    QVERIFY(!core::analysis::wantCandidateAnalysis(true, true));
}

// M3：查询轮次的代次/单飞状态独立于 MainWindow，可单测。
void FlowTest::querySessionControllerOwnsGeneration()
{
    app::QuerySessionController session;

    // 未拿到单飞名额时不得推进代次，避免"每拍都发、每份回包都被丢弃"的活锁。
    QCOMPARE(session.beginRound(false), quint64(0));
    QCOMPARE(session.generation(), quint64(0));
    QVERIFY(!session.roundActive());

    const quint64 g1 = session.beginRound(true);
    QCOMPARE(g1, quint64(1));
    QVERIFY(session.roundActive());
    QVERIFY(session.accepts(g1));
    QVERIFY(!session.accepts(0));
    QVERIFY(!session.accepts(2));

    // 看门狗到期：代次推进、轮次结束，迟到回包不再被接受。
    const quint64 g2 = session.expireWatchdog();
    QCOMPARE(g2, quint64(2));
    QVERIFY(!session.roundActive());
    QVERIFY(!session.accepts(g1));
    QVERIFY(session.accepts(g2));

    // 用户停止同样推进代次。
    const quint64 g3 = session.stopRound();
    QCOMPARE(g3, quint64(3));
    QVERIFY(!session.accepts(g2));
    QVERIFY(session.accepts(g3));

    // 新的一轮重新占位，代次继续递增。
    const quint64 g4 = session.beginRound(true);
    QCOMPARE(g4, quint64(4));
    QVERIFY(session.roundActive());
}

// 评审 11 / A2：控制器自持单飞名额 -> 代次登记 -> 看门狗；stop 投递 cancel 并发出 UI 信号。
void FlowTest::querySessionClaimsAndNotifies()
{
    app::QuerySessionController session;

    int cancels = 0;
    quint64 sunkGeneration = 0;
    int watchdogSignals = 0;
    int stoppedSignals = 0;
    session.setCancel([&cancels]() { ++cancels; });
    session.setGenSink([&sunkGeneration](quint64 g) { sunkGeneration = g; });
    connect(&session, &app::QuerySessionController::watchdogTimedOut,
            [&watchdogSignals]() { ++watchdogSignals; });
    connect(&session, &app::QuerySessionController::roundStopped,
            [&stoppedSignals]() { ++stoppedSignals; });

    // 抢到 app 侧名额才推进代次并登记给 presenter；看门狗启动。
    const quint64 g1 = session.beginRound();
    QCOMPARE(g1, quint64(1));
    QCOMPARE(sunkGeneration, g1);
    QVERIFY(session.watchdogActive());

    // A2：名额未归还前第二次 beginRound 直接失败——不再询问 net 层，
    // 也不推进代次、启表或登记（双击/定时器重合时不会作废在途结果）。
    QCOMPARE(session.beginRound(), quint64(0));
    QCOMPARE(session.generation(), g1);
    QCOMPARE(sunkGeneration, g1);
    QVERIFY(session.watchdogActive());

    // F10：旧轮失败事实不得结算当前轮；带身份的 settle 只受理活跃匹配轮。
    QVERIFY(!session.settle(g1 - 1));
    QVERIFY(session.watchdogActive());
    // settle：停表并归还名额，但代次不变、不投 cancel。
    QVERIFY(session.settle(g1));
    QVERIFY(!session.settle(g1)); // 同一轮的重复失败不得再次结算
    QVERIFY(!session.watchdogActive());
    QCOMPARE(cancels, 0);
    QCOMPARE(session.generation(), g1);

    // stop：推进代次 + 投递 cancel + 发 roundStopped；名额同步归还。
    const quint64 g2 = session.stopRound();
    QCOMPARE(g2, quint64(2));
    QCOMPARE(sunkGeneration, g2);
    QCOMPARE(cancels, 1);
    QCOMPARE(stoppedSignals, 1);
    QVERIFY(!session.accepts(g1));
    QVERIFY(session.accepts(g2));

    // 看门狗到期（缩短间隔实测触发）：推进代次 + cancel + 发 watchdogTimedOut。
    // g3 能开出来本身即证明 stopRound 归还了名额。
    session.setWatchdogIntervalMs(20);
    const quint64 g3 = session.beginRound();
    QCOMPARE(g3, quint64(3));
    QTRY_VERIFY_WITH_TIMEOUT(watchdogSignals == 1, 1000);
    QCOMPARE(cancels, 2);
    QVERIFY(!session.accepts(g3));
    QVERIFY(!session.watchdogActive());

    // 看门狗超时归还名额后仍可继续下一轮（超时本身已推进一代到 4）。
    const quint64 g4 = session.beginRound();
    QCOMPARE(g4, quint64(5));
    QVERIFY(session.watchdogActive());
}

// M9/H3：启动策略走 detached，成功返回 pid、失败返回 0；不保留进程实例。
void FlowTest::upgradeLauncherStartsDetached()
{
    // 注入假启动函数：验证策略把 program 原样传出、只用 pid 判定成功。
    // 注意 lambda 内不能用 QCOMPARE（它展开成 return，会与 bool 返回冲突）。
    bool programForwarded = false;
    app::UpgradeLauncher ok([&programForwarded](const QString &program, qint64 *pid) {
        programForwarded = (program == QStringLiteral("new-version.exe"));
        *pid = 4321;
        return true;
    });
    QCOMPARE(ok.startDetached(QStringLiteral("new-version.exe")), qint64(4321));
    QVERIFY(programForwarded);

    app::UpgradeLauncher failed([](const QString &, qint64 *pid) {
        *pid = 0;
        return false;
    });
    QCOMPARE(failed.startDetached(QStringLiteral("new-version.exe")), qint64(0));

    // startDetached 成功但 pid 无效也按失败处理（防御异常实现）。
    app::UpgradeLauncher bogus([](const QString &, qint64 *pid) {
        *pid = -1;
        return true;
    });
    QCOMPARE(bogus.startDetached(QStringLiteral("x")), qint64(0));
}

void FlowTest::queryRequestBuilderFreezesConfigAndSelection()
{
    ConfigData config;
    config.userConfig.tourDate = QStringLiteral("2026-12-20");
    config.candidateSetting.isCandidate = true;
    config.candidateSetting.onlyCandidate = false;
    config.candidateSetting.prioCandidate = true;

    core::SelectionContext selection;
    selection.seatTypes = { QStringLiteral("A"), QStringLiteral("F") };

    const auto request = app::buildQueryRequest(config, selection, 7, true, false);
    QCOMPARE(request.generation, quint64(7));
    QCOMPARE(request.date, QStringLiteral("2026-12-20"));
    QCOMPARE(request.seatTypes, selection.seatTypes);
    QVERIFY(request.grabMode);
    QVERIFY(request.wantTicket);
    QVERIFY(request.candidateFirst);
    QVERIFY(!request.onlyCandidate);
    QCOMPARE(request.candidateSnapshot.context.seatTypes, selection.seatTypes);
    QCOMPARE(request.ticketSnapshot.context.seatTypes, selection.seatTypes);

    // 候补已兑现时不再产出候选分析；非抢票时按普通查询处理。
    const auto afterCandidate = app::buildQueryRequest(config, selection, 8, true, true);
    QVERIFY(!afterCandidate.wantCandidate);
    const auto manual = app::buildQueryRequest(config, selection, 9, false, false);
    QVERIFY(!manual.grabMode);
    QVERIFY(!manual.wantTicket);
    QVERIFY(!manual.wantCandidate);
}

QTEST_MAIN(FlowTest)
#include "tst_flows.moc"
