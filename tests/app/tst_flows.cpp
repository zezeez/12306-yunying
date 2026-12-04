#include "fakes.h"

#include "app/flows/sessionflow.h"
#include "app/flows/stopstationflow.h"
#include "app/flows/updateflow.h"
#include "app/presentation/grabcontroller.h"
#include "app/state/selectionmodel.h"
#include "core/config/configdata.h"
#include "net/transport/networkexecutor.h"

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
    app::GrabController grab(&executor, &login, &order, &config, &selection);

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
    app::GrabController grab(&executor, &login, &order, &config, &selection);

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
    QVariantMap payload;
    int results = 0;
    connect(&flow, &app::StopStationFlow::stopStationResultReady, &flow,
            [&title, &payload, &results](const QString &t, const QVariantMap &data) {
                ++results;
                title = t;
                payload = data;
            });
    const QVariantMap data{{QStringLiteral("data"), QStringLiteral("rows")}};
    flow.show(data);
    QCOMPARE(results, 1);
    QCOMPARE(title, QStringLiteral("停靠站信息"));
    QCOMPARE(payload, data);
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

    const QVariantMap verInfo{
        {QStringLiteral("version"), QStringLiteral("6.12.2")},
        {QStringLiteral("downloadUrl"), QStringLiteral("https://example.com/update.7z")},
        {QStringLiteral("sha256"), QStringLiteral("abc123")},
        {QStringLiteral("changeLog"), QStringLiteral("fixes")}
    };
    flow.showUpdateInfo({{QStringLiteral("status"), 1}, {QStringLiteral("verInfo"), verInfo}});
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
    flow.showUpdateInfo({{QStringLiteral("status"), 2}, {QStringLiteral("msg"), QStringLiteral("boom")}});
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

    const QVariantMap verInfo{
        {QStringLiteral("version"), QStringLiteral("6.12.2")},
        {QStringLiteral("downloadUrl"), QStringLiteral("https://example.com/update.7z")},
        {QStringLiteral("sha256"), QStringLiteral("abc123")},
        {QStringLiteral("changeLog"), QStringLiteral("fixes")}
    };

    // 清单没过校验：地址不在白名单/缺摘要/明文传输，都会落到这里。
    upgrade.manifestOk = false;
    flow.showUpdateInfo({{QStringLiteral("status"), 1}, {QStringLiteral("verInfo"), verInfo}});
    QCOMPARE(upgrade.manifestChecks, 1);
    QCOMPARE(confirmations, 0);
    QCOMPARE(errors, 1);
    QCOMPARE(upgrade.prepareCalls, 0);

    // 版本低于当前版本：被重放的旧清单不装。
    upgrade.manifestOk = true;
    QVariantMap oldVerInfo = verInfo;
    oldVerInfo[QStringLiteral("version")] = QStringLiteral("0.0.1");
    flow.showUpdateInfo({{QStringLiteral("status"), 1}, {QStringLiteral("verInfo"), oldVerInfo}});
    QCOMPARE(confirmations, 0);
    QCOMPARE(errors, 2);
    QCOMPARE(upgrade.prepareCalls, 0);
}

QTEST_MAIN(FlowTest)
#include "tst_flows.moc"
