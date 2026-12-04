#include "fakes.h"

#include "app/flows/sessionflow.h"
#include "app/flows/stopstationflow.h"
#include "app/flows/updateflow.h"
#include "app/presentation/grabcontroller.h"
#include "app/state/selectionmodel.h"
#include "core/config/configdata.h"
#include "core/protocol/stopstation.h"
#include "core/protocol/updateinfo.h"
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
    void stopStationFlowOnlyEmitsIntent();
    void updateFlowDefersDownloadToConfirmation();
    void updateFlowRejectsBadManifest();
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
    QCOMPARE(stateChanges, 1);
    QVERIFY(lastActive);
    QVERIFY(grab.isGrabbing());
    QCOMPARE(order.snapshotCalls, 1);
    QCOMPARE(login.loginConfCalls, 1);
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
}

QTEST_MAIN(FlowTest)
#include "tst_flows.moc"
