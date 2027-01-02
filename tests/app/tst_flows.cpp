#include "fakes.h"

#include "app/controllers/queryrequestbuilder.h"
#include "app/controllers/querysessioncontroller.h"
#include "app/flows/sessionflow.h"
#include "app/flows/stopstationflow.h"
#include "app/flows/updateflow.h"
#include "app/presentation/analysismessages.h"
#include "app/presentation/grabcontroller.h"
#include "app/presentation/querypresenter.h"
#include "app/services/upgradelauncher.h"
#include "app/state/first_query_rtt.h"
#include "app/state/selectionmodel.h"
#include "app/state/upgradestatemachine.h"
#include "core/config/configdata.h"
#include "core/domain/train_fields.h"
#include "core/domain/train_description.h"
#include "core/log/log_bus.h"
#include "core/protocol/stopstation.h"
#include "core/protocol/updateinfo.h"
#include "core/selection/analysis_batch.h"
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
    void grabConfirmationEscapesFieldsAndKeepsTrainParentheses();
    void grabStopNeedsNoConfirmation();
    void grabPendingIsDistinctFromGrabbing();
    void grabFirstQueryIsImmediate();
    void grabRoundFinishedReschedulesWithoutDoubleInterval();
    void candidateSkippedMessagesAreAggregated();
    void pendingFixedTimePrewarmsConnection();
    void pendingFixedTimeChecksLoginTwoMinutesBeforeTarget();
    void pendingFixedTimeSkipsLoginCheckBeyondTwoMinutes();
    void pendingFixedTimeGrabsWithoutLoginProbe();
    void fixedTimeOptimizeStartsFirstQueryHalfRttEarly();
    void firstQueryRttStoreHodgesLehmannAndClears();
    void earlyFixedTimeNotOnSaleRetriesImmediatelyOnce();
    void fixedTimeExpiredNeverStartsGrabbing();
    void stopStationFlowOnlyEmitsIntent();
    void stopStationFlowReportsFailuresAndBusy();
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
    // 请求组装是纯函数，不依赖 QWidget。
    void queryRequestBuilderFreezesConfigAndSelection();
    void flowCommandsBuiltFromFrozenSelection();
    // 无票（ticketAttempted=false）时仍允许按抢票开关 + 换条件标志补查沿途站。
    void midStationRequeryAllowedWhenNoTicketAttempted();
    // 买长场景的 extraStations 为负，文案须显示正数站数。
    void midStationMessageUsesAbsoluteStationCounts();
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

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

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
    // 确认后直接进入抓票，不再单独探测登录态。
    QVERIFY(grab.isGrabbing());
    QCOMPARE(stateChanges, 1);
    QVERIFY(lastActive);
    QVERIFY(grab.isGrabbing());
    QCOMPARE(order.snapshotCalls, 1);
}

void FlowTest::grabConfirmationEscapesFieldsAndKeepsTrainParentheses()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToCode = QStringLiteral("SHH");
    config.userConfig.staFromName = QStringLiteral("北<b>京");
    config.userConfig.staToName = QStringLiteral("上海&南");
    config.userConfig.tourDate = QStringLiteral("2026-12-04");

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("张三<&>")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey key(QStringLiteral("G1"), QStringLiteral("北京南"),
                                     QStringLiteral("上海虹桥"));
    selection.setTrains({key}, {key});

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

    QString question;
    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&question, &answer](const QString &, const QString &q, FlowPromptStyle,
                                 const FlowConfirmation &onYes) {
                question = q;
                answer = onYes;
            });
    grab.toggle();
    QVERIFY(!question.isEmpty());

    // 车次保留完整左右括号（与 core::trainKeyText 一致），不残留裸右括号。
    const QString expectedTrain = core::trainKeyText(key);
    QVERIFY(question.contains(expectedTrain));
    QVERIFY(!question.contains(QStringLiteral("G1 北京南 上海虹桥)")));

    // 乘车人、站名等用户/服务端字段插值已 HTML 转义，注入标记不会成为标签。
    QVERIFY(question.contains(QStringLiteral("张三&lt;&amp;&gt;")));
    QVERIFY(!question.contains(QStringLiteral("张三<&>")));
    QVERIFY(question.contains(QStringLiteral("北&lt;b&gt;京")));
    QVERIFY(!question.contains(QStringLiteral("北<b>京")));
    QVERIFY(question.contains(QStringLiteral("上海&amp;南")));

    if (answer) {
        answer(false);
    }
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

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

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
// 失效场景：用一个 bool 同时表示这两件事，后台维护避让定时器直接调 toggle()，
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

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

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

// 抓票状态进入后首轮查询必须在同一事件内立即发出，而不是固定空等 1 秒。
void FlowTest::grabFirstQueryIsImmediate()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToCode = QStringLiteral("AOH");
    config.userConfig.staFromName = QStringLiteral("北京南");
    config.userConfig.staToName = QStringLiteral("上海虹桥");
    config.userConfig.tourDate = QStringLiteral("2026-12-04");

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains(QList<core::TrainIdentifyKey>{train}, QSet<core::TrainIdentifyKey>{train});

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int queryCount = 0;
    connect(&grab, &app::GrabController::queryDue, &grab, [&queryCount]() { ++queryCount; });

    grab.toggle();
    answer(true);
    QVERIFY(grab.isGrabbing());
    QCOMPARE(queryCount, 1);
    grab.stopGrab();
    QCOMPARE(queryCount, 1);
}

// 本轮慢回包超过轮询间隔时，结算后应立刻补下一拍，而不是固定节拍再等满整拍。
void FlowTest::grabRoundFinishedReschedulesWithoutDoubleInterval()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToCode = QStringLiteral("AOH");
    config.userConfig.staFromName = QStringLiteral("北京南");
    config.userConfig.staToName = QStringLiteral("上海虹桥");
    config.userConfig.tourDate = QStringLiteral("2026-12-04");
    config.grabSetting.grabMode = ECUSTOM;
    config.grabSetting.grabIntervalSeconds = 1;

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains(QList<core::TrainIdentifyKey>{train}, QSet<core::TrainIdentifyKey>{train});

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int queryCount = 0;
    connect(&grab, &app::GrabController::queryDue, &grab, [&queryCount]() { ++queryCount; });

    grab.toggle();
    answer(true);
    QCOMPARE(queryCount, 1);
    // 模拟本轮回包耗时 1.2s（已超过 1s 间隔）：期间兜底节拍不得另起一拍。
    QTest::qWait(1200);
    QCOMPARE(queryCount, 1);
    grab.onRoundFinished();
    QTRY_COMPARE(queryCount, 2);
    grab.stopGrab();
}

// 同一轮重复的（车次×席别）候补跳过事实聚合成一条日志，去重且不刷屏。
void FlowTest::candidateSkippedMessagesAreAggregated()
{
    core::analysis::CandidateResult result;
    auto add = [&result](const QString &train, const QString &seat) {
        core::analysis::AnalysisEvent event;
        event.kind = core::analysis::AnalysisEvent::Kind::CandidateSeatSkipped;
        event.trainCode = train;
        event.seatName = seat;
        result.events.append(event);
    };
    add(QStringLiteral("G1"), QStringLiteral("二等座"));
    add(QStringLiteral("G1"), QStringLiteral("二等座"));
    add(QStringLiteral("G2"), QStringLiteral("一等座"));
    const QStringList messages = app::candidateMessages(result);
    QCOMPARE(messages.size(), 1);
    QVERIFY(messages.first().contains(QStringLiteral("G1 二等座")));
    QVERIFY(messages.first().contains(QStringLiteral("G2 一等座")));
}

// 定时抢票进入开售前预热窗口时发出一次连接预热请求；排队期不提前发查询。
void FlowTest::pendingFixedTimePrewarmsConnection()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToCode = QStringLiteral("AOH");
    config.userConfig.staFromName = QStringLiteral("北京南");
    config.userConfig.staToName = QStringLiteral("上海虹桥");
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

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int preconnectCount = 0;
    int queryCount = 0;
    connect(&grab, &app::GrabController::preconnectTicketHostRequested, &grab,
            [&preconnectCount]() { ++preconnectCount; });
    connect(&grab, &app::GrabController::queryDue, &grab, [&queryCount]() { ++queryCount; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::Pending);
    QCOMPARE(preconnectCount, 1);
    QCOMPARE(queryCount, 0);

    QTRY_COMPARE_WITH_TIMEOUT(grab.state(), app::GrabState::Grabbing, 6000);
    QCOMPARE(queryCount, 1);
    grab.stopGrab();
}

// 定时抢票进入开抢前 2 分钟窗口时只发一次登录态预警探测（不阻断到点进入抓票）。
void FlowTest::pendingFixedTimeChecksLoginTwoMinutesBeforeTarget()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("上海虹桥");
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

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int loginCheckCount = 0;
    connect(&grab, &app::GrabController::preGrabLoginCheckRequested, &grab,
            [&loginCheckCount]() { ++loginCheckCount; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::Pending);
    QCOMPARE(loginCheckCount, 1);

    // 等待期间与进入抓票后都不再重复探测。
    QTRY_COMPARE_WITH_TIMEOUT(grab.state(), app::GrabState::Grabbing, 6000);
    QCOMPARE(loginCheckCount, 1);
    grab.stopGrab();
}

// 目标仍在 2 分钟窗口外时不得提前发登录态预警探测。
void FlowTest::pendingFixedTimeSkipsLoginCheckBeyondTwoMinutes()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("上海虹桥");
    config.grabSetting.fixedTimeGrab = true;
    const QDateTime trigger = QDateTime::currentDateTime().addSecs(125);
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

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int loginCheckCount = 0;
    connect(&grab, &app::GrabController::preGrabLoginCheckRequested, &grab,
            [&loginCheckCount]() { ++loginCheckCount; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::Pending);
    QCOMPARE(loginCheckCount, 0);
    grab.stopGrab();
}

// 定时抢票到点直接进入抓票：无阻断式登录探测，登录态由 5 分钟保活与
// 开抢前 2 分钟的预警探测维护，失效时由下单/候补流程第一步要求重新登录。
void FlowTest::pendingFixedTimeGrabsWithoutLoginProbe()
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

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::Pending);
    QCOMPARE(order.snapshotCalls, 0);

    // 到点直接进 Grabbing：没有前置登录探测这一步。
    QTRY_COMPARE_WITH_TIMEOUT(grab.state(), app::GrabState::Grabbing, 6000);
    QVERIFY(grab.isGrabbing());
    QCOMPARE(order.snapshotCalls, 1);
}

// 定时抢票优化：平均 RTT 2000ms 时「提前 1/2 RTT」应在目标时刻前 1000ms 发起首轮查询。
void FlowTest::fixedTimeOptimizeStartsFirstQueryHalfRttEarly()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.grabSetting.fixedTimeGrab = true;
    config.grabSetting.fixedTimeOptimize = EGRABTIMEOPTIMIZEHALFRTT;
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime target = now.addSecs(4);
    const qint64 wallRemaining = now.msecsTo(target);
    config.grabSetting.grabTicketDate = target.toString(QStringLiteral("MM-dd"));
    config.grabSetting.grabTicketHour = target.time().hour();
    config.grabSetting.grabTicketMinute = target.time().minute();
    config.grabSetting.grabTicketSecond = target.time().second();

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains(QList<core::TrainIdentifyKey>{train}, QSet<core::TrainIdentifyKey>{train});

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);
    grab.setAverageRttProvider([]() { return 2000; });

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int queryCount = 0;
    connect(&grab, &app::GrabController::queryDue, &grab, [&queryCount]() { ++queryCount; });

    QElapsedTimer clock;
    clock.start();
    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::Pending);
    QTRY_COMPARE_WITH_TIMEOUT(grab.state(), app::GrabState::Grabbing, 6000);
    QCOMPARE(queryCount, 1);
    // 目标时刻前约 1000ms 已进入抓票并发出首轮查询，且不会提前超过 1/2 RTT 太多。
    QVERIFY(clock.elapsed() < wallRemaining - 200);
    QVERIFY(clock.elapsed() > wallRemaining - 1700);
    QVERIFY(grab.isEarlyFirstQueryPending());
    grab.stopGrab();
}

// 首查 RTT 独立统计：只收成功样本，环形缓冲区保留最近 32 次采样，
// 均值取 Hodges–Lehmann 估计量（两两均值的中位数），clear() 后回到无采样。
void FlowTest::firstQueryRttStoreHodgesLehmannAndClears()
{
    app::FirstQueryRttStore store;
    QCOMPARE(store.averageMs(), -1);
    QCOMPARE(store.sampleCount(), 0);

    // 失败/取消样本（<=0）不得入窗污染均值。
    store.addSample(0);
    store.addSample(-120);
    QCOMPARE(store.averageMs(), -1);
    QCOMPARE(store.sampleCount(), 0);

    // 两样本时 HL 退化为中点。
    store.addSample(100);
    store.addSample(300);
    QCOMPARE(store.sampleCount(), 2);
    QCOMPARE(store.averageMs(), 200);

    // 对称小样本：HL 与算术均值一致。
    store.clear();
    store.addSample(100);
    store.addSample(200);
    store.addSample(300);
    store.addSample(400);
    QCOMPARE(store.sampleCount(), 4);
    QCOMPARE(store.averageMs(), 250);

    // 单个极端异常值不拉偏：5 个 10 + 1 个 1000，两两和 21 个，
    // 前 15 个均为 20，中位数仍是 20/2 = 10（算术均值会是 175）。
    store.clear();
    for (int i = 0; i < 5; ++i) {
        store.addSample(10);
    }
    store.addSample(1000);
    QCOMPARE(store.sampleCount(), 6);
    QCOMPARE(store.averageMs(), 10);

    // 环形缓冲区滑动窗口：写满 32 个 100 后再来一个 10000，
    // 最旧的 100 被覆盖；528 个两两和中 496 个为 200，中位数不变。
    store.clear();
    for (int i = 0; i < app::FirstQueryRttStore::kCapacity; ++i) {
        store.addSample(100);
    }
    QCOMPARE(store.sampleCount(), app::FirstQueryRttStore::kCapacity);
    QCOMPARE(store.averageMs(), 100);
    store.addSample(10000);
    QCOMPARE(store.sampleCount(), app::FirstQueryRttStore::kCapacity);
    QCOMPARE(store.averageMs(), 100);

    // 切换 CDN 节点/开关 CDN 时清空旧服务器样本。
    store.clear();
    QCOMPARE(store.averageMs(), -1);
    QCOMPARE(store.sampleCount(), 0);
}

// 提前首查尚未开售时立即补一次查询，之后恢复刷票模式节拍。
void FlowTest::earlyFixedTimeNotOnSaleRetriesImmediatelyOnce()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staToName = QStringLiteral("北京南");
    config.grabSetting.fixedTimeGrab = true;
    config.grabSetting.fixedTimeOptimize = EGRABTIMEOPTIMIZEHALFRTT;
    const QDateTime target = QDateTime::currentDateTime().addSecs(3);
    config.grabSetting.grabTicketDate = target.toString(QStringLiteral("MM-dd"));
    config.grabSetting.grabTicketHour = target.time().hour();
    config.grabSetting.grabTicketMinute = target.time().minute();
    config.grabSetting.grabTicketSecond = target.time().second();

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains(QList<core::TrainIdentifyKey>{train}, QSet<core::TrainIdentifyKey>{train});

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);
    grab.setAverageRttProvider([]() { return 1200; }); // 提前 600ms

    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    int queryCount = 0;
    connect(&grab, &app::GrabController::queryDue, &grab, [&queryCount]() { ++queryCount; });

    grab.toggle();
    answer(true);
    QTRY_COMPARE_WITH_TIMEOUT(queryCount, 1, 5000);
    QVERIFY(grab.isEarlyFirstQueryPending());

    grab.noteEarlyQueryNotOnSale(true);
    grab.onRoundFinished();
    QVERIFY(!grab.isEarlyFirstQueryPending());
    QElapsedTimer retryClock;
    retryClock.start();
    QTRY_COMPARE_WITH_TIMEOUT(queryCount, 2, 500);
    // 立即补查：只经事件循环下一拍，不再有 100ms 延迟。
    QVERIFY(retryClock.elapsed() < 80);

    // 补查机会只给一次：再报「尚未开售」也不得立即再补。
    grab.noteEarlyQueryNotOnSale(true);
    grab.onRoundFinished();
    QTest::qWait(300);
    QCOMPARE(queryCount, 2);
    grab.stopGrab();
}

// 过期日期/时刻必须阻止启动并给出可见错误，绝不退化成"立即开抢"或排到明年。
void FlowTest::fixedTimeExpiredNeverStartsGrabbing()
{
    ConfigData config;
    config.userConfig.staFromCode = QStringLiteral("VNP");
    config.userConfig.staFromName = QStringLiteral("北京南");
    config.userConfig.staToName = QStringLiteral("上海虹桥");
    config.userConfig.staToCode = QStringLiteral("AOH");
    config.grabSetting.fixedTimeGrab = true;
    config.grabSetting.grabTicketDate =
        QDate::currentDate().addDays(-2).toString(QStringLiteral("yyyy-MM-dd"));
    config.grabSetting.grabTicketHour = 8;
    config.grabSetting.grabTicketMinute = 0;
    config.grabSetting.grabTicketSecond = 0;

    SelectionModel selection;
    selection.setPassengers(QStringList{QStringLiteral("乘客甲")});
    selection.setSeatTypes({QStringLiteral("二等座")});
    const core::TrainIdentifyKey train(QStringLiteral("G1"),
                                        QStringLiteral("北京南"),
                                        QStringLiteral("上海虹桥"));
    selection.setTrains(QList<core::TrainIdentifyKey>{train}, QSet<core::TrainIdentifyKey>{train});

    FakeOrderFlowService order;
    net::NetworkExecutor executor;
    app::GrabController grab(&executor, &order, &config, &selection, nullptr);
    FlowConfirmation answer;
    connect(&grab, &app::GrabController::confirmationRequested, &grab,
            [&answer](const QString &, const QString &, FlowPromptStyle,
                      const FlowConfirmation &onYes) { answer = onYes; });
    QStringList failedFields;
    QString failedMessage;
    connect(&grab, &app::GrabController::validationFailedMulti, &grab,
            [&](const QStringList &fields, const QString &message) {
                failedFields = fields;
                failedMessage = message;
            });

    grab.toggle();
    answer(true);
    QCOMPARE(grab.state(), app::GrabState::Idle);
    QVERIFY(!grab.isActive());
    QVERIFY(failedFields.contains(QStringLiteral("time")));
    QVERIFY(!failedMessage.isEmpty());
    QCOMPARE(order.snapshotCalls, 0);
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

void FlowTest::stopStationFlowReportsFailuresAndBusy()
{
    ConfigData config;
    config.userConfig.tourDate = QStringLiteral("2026-12-04");
    FakeQueryService query;
    net::NetworkExecutor executor;
    app::StopStationFlow flow(&executor, &query, &config);

    QStringList selection;
    flow.setSelectionReader([&selection]() { return selection; });

    int failures = 0;
    QList<bool> busy;
    QString lastReason;
    connect(&flow, &app::StopStationFlow::failure, &flow,
            [&failures, &lastReason](const QString &reason) {
                ++failures;
                lastReason = reason;
            });
    connect(&flow, &app::StopStationFlow::queryBusyChanged, &flow,
            [&busy](bool value) { busy.append(value); });

    // 1) 未选中行：静默路径要有反馈，且不发请求。
    flow.querySelected();
    QCOMPARE(failures, 1);
    QVERIFY(!lastReason.isEmpty());
    QCOMPARE(query.stopStationCalls, 0);
    QVERIFY(busy.isEmpty());

    // 2) 未选日期：同样反馈，不发请求。
    selection = {QStringLiteral("G1"), QStringLiteral("VNP"), QStringLiteral("VNP")};
    config.userConfig.tourDate.clear();
    flow.querySelected();
    QCOMPARE(failures, 2);
    QCOMPARE(query.stopStationCalls, 0);

    // 3) 正常发起：进入在途，投递一次请求；在途重复触发不再发。
    config.userConfig.tourDate = QStringLiteral("2026-12-04");
    flow.querySelected();
    QCOMPARE(failures, 2);
    QCOMPARE(query.stopStationCalls, 1);
    QCOMPARE(busy.size(), 1);
    QVERIFY(busy.first());
    flow.querySelected();
    QCOMPARE(query.stopStationCalls, 1);

    // 4) 网络失败：清在途并给出原因。
    emit query.stopStationFailed(QStringLiteral("网络超时"));
    QCOMPARE(failures, 3);
    QCOMPARE(lastReason, QStringLiteral("网络超时"));
    QCOMPARE(busy.size(), 2);
    QVERIFY(!busy.last());

    // 5) 空结果：同样反馈并清在途。先重新发起一轮。
    flow.querySelected();
    QCOMPARE(query.stopStationCalls, 2);
    flow.show(core::StopStationTable());
    QCOMPARE(failures, 4);
    QVERIFY(!lastReason.isEmpty());
    QCOMPARE(busy.size(), 4);
    QVERIFY(!busy.last());

    // 6) 非空结果：交付意图，不应产生失败反馈。
    core::StopStationTable table;
    core::StopStationRow row;
    row.stationName = QStringLiteral("北京南");
    table.rows.append(row);
    flow.querySelected();
    QCOMPARE(query.stopStationCalls, 3);
    int intents = 0;
    connect(&flow, &app::StopStationFlow::stopStationResultReady, &flow,
            [&intents]() { ++intents; });
    flow.show(table);
    QCOMPARE(intents, 1);
    QCOMPARE(failures, 4);
    QVERIFY(!busy.last());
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

// 取消/失败必须是终态，终态之后还要能直接重试；每个异步回调在推进前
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

// 座位/铺位与车次号映射纳入唯一快照；换查询条件一次性清空并广播，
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

    // t=1.0 发起 (gen=1)，占位成功 → 代次推进到 1。
    presenter.setAnalysisGeneration(1);

    // t=2.0 的  被网络侧单飞丢弃，界面没有推进代次。
    // 若这里误把代次推到 2，下面的  回包就会被当作过期结果丢掉。

    // t=2.5  回包(gen=1) 必须被接受：这正是原缺陷里会被误杀的那一份。
    reply.generation = 1;
    presenter.onTicketAnalysisReady(reply);
    QCOMPARE(rowsReadyCount, 1);

    // t=3.0 发起 (gen=3)，控制器推进代次；t=4.0 的  被丢弃不推进。
    presenter.setAnalysisGeneration(3);

    // t=3.5  的迟到副本(gen=1) 必须被丢弃。
    reply.generation = 1;
    presenter.onTicketAnalysisReady(reply);
    QCOMPARE(rowsReadyCount, 1);

    // t=4.5  回包(gen=3) 必须被接受。
    reply.generation = 3;
    presenter.onTicketAnalysisReady(reply);
    QCOMPARE(rowsReadyCount, 2);
}

void FlowTest::querySettledFiresForEmptyAndAcceptedResults()
{
    // 零结果查询也必须发出终态事实，界面才能清忙态/停看门狗，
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

    // 控制器推进到下一轮 gen=2：旧轮 gen=1 的迟到回包不得再发终态。
    presenter.setAnalysisGeneration(2);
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

    // 候补已成功 + 只候补模式：控制器推进到 gen=2，终态提前收尾，不再处理结果。
    const int rowsBefore = rowsReady;
    const int logsBefore = logLines;
    presenter.setAnalysisGeneration(2);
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

// 查询轮次的代次/单飞状态独立于 MainWindow，可单测。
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

// 控制器自持单飞名额 -> 代次登记 -> 看门狗；stop 投递 cancel 并发出 UI 信号。
void FlowTest::querySessionClaimsAndNotifies()
{
    app::QuerySessionController session;

    int cancels = 0;
    quint64 sunkGeneration = 0;
    int watchdogSignals = 0;
    int stoppedSignals = 0;
    bool lastStopRetry = false;
    session.setCancel([&cancels]() { ++cancels; });
    session.setGenSink([&sunkGeneration](quint64 g) { sunkGeneration = g; });
    connect(&session, &app::QuerySessionController::watchdogTimedOut,
            [&watchdogSignals]() { ++watchdogSignals; });
    connect(&session, &app::QuerySessionController::roundStopped,
            [&stoppedSignals, &lastStopRetry](bool retry) {
                ++stoppedSignals;
                lastStopRetry = retry;
            });

    // 抢到 app 侧名额才推进代次并登记给 presenter；看门狗启动。
    const quint64 g1 = session.beginRound();
    QCOMPARE(g1, quint64(1));
    QCOMPARE(sunkGeneration, g1);
    QVERIFY(session.watchdogActive());

    // 名额未归还前第二次 beginRound 直接失败——不再询问 net 层，
    // 也不推进代次、启表或登记（双击/定时器重合时不会作废在途结果）。
    QCOMPARE(session.beginRound(), quint64(0));
    QCOMPARE(session.generation(), g1);
    QCOMPARE(sunkGeneration, g1);
    QVERIFY(session.watchdogActive());

    // 旧轮失败事实不得结算当前轮；带身份的 settle 只受理活跃匹配轮。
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
    // 用户主动停止默认落"重试"。
    QVERIFY(lastStopRetry);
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

    // 下单成功等流程终止作废在途查询轮时传 false：信号必须带出"不落重试"，
    // 窗口据此把查询按钮复位为"查询"（此前统一落"重试"，按钮回不去）。
    const quint64 g5 = session.stopRound(false);
    QCOMPARE(g5, quint64(6));
    QCOMPARE(stoppedSignals, 2);
    QVERIFY(!lastStopRetry);
}

// 启动策略走 detached，成功返回 pid、失败返回 0；不保留进程实例。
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
    // 收敛：选座与车次号映射在发起时冻结，随请求进网络线程组装下单命令。
    core::SeatChoice choice;
    choice.seats = QStringLiteral("3A");
    choice.bedLow = 1;
    selection.seatChoices.insert(QLatin1Char('M'), choice);
    selection.trainNoMap.insert(QStringLiteral("G1"), QStringLiteral("24000000G1"));

    const auto request =
        app::buildQueryRequest(config, selection, 7, true, false, true);
    QCOMPARE(request.generation, quint64(7));
    QCOMPARE(request.date, QStringLiteral("2026-12-20"));
    QCOMPARE(request.seatTypes, selection.seatTypes);
    QVERIFY(request.grabMode);
    QVERIFY(request.wantTicket);
    QVERIFY(request.candidateFirst);
    QVERIFY(!request.onlyCandidate);
    QCOMPARE(request.candidateSnapshot.context.seatTypes, selection.seatTypes);
    QCOMPARE(request.ticketSnapshot.context.seatTypes, selection.seatTypes);
    // 冻结字段逐值断言：presenter 不再参与，网络线程只读这些值。
    QCOMPARE(request.seatChoices.value(QLatin1Char('M')).seats, QStringLiteral("3A"));
    QCOMPARE(request.seatChoices.value(QLatin1Char('M')).bedLow, 1);
    QCOMPARE(request.trainNoMap.value(QStringLiteral("G1")), QStringLiteral("24000000G1"));
    QVERIFY(request.requeryMidStation);

    // 候补已兑现时不再产出候选分析；非抢票时按普通查询处理。
    const auto afterCandidate =
        app::buildQueryRequest(config, selection, 8, true, true, false);
    QVERIFY(!afterCandidate.wantCandidate);
    const auto manual =
        app::buildQueryRequest(config, selection, 9, false, false, false);
    QVERIFY(!manual.grabMode);
    QVERIFY(!manual.wantTicket);
    QVERIFY(!manual.wantCandidate);
    QVERIFY(!manual.requeryMidStation);
}

void FlowTest::flowCommandsBuiltFromFrozenSelection()
{
    // 收敛的可执行验证：下单命令的选座来自发起时冻结的 AnalysisRequest，
    // 而不是回读界面。用纯函数构造命令，断言席别/选座/床铺逐值取自冻结快照。
    core::analysis::AnalysisRequest request;
    request.date = QStringLiteral("2026-12-20");
    core::SeatChoice choice;
    choice.seats = QStringLiteral("6A");
    choice.bedLow = 2;
    choice.bedMiddle = 3;
    choice.bedHigh = 4;
    request.seatChoices.insert(QLatin1Char('M'), choice);
    request.trainNoMap.insert(QStringLiteral("G2"), QStringLiteral("24000000G2"));

    core::analysis::TicketQueryAnalysis analysis;
    analysis.generation = 11;
    analysis.outcome.ticketAttempted = true;
    analysis.outcome.ticket.train.valid = true;
    analysis.outcome.ticket.train.index = 0;
    analysis.outcome.ticket.submit.submitTicketInfo = QStringLiteral("new-ticket");
    analysis.outcome.ticket.submit.oldPassengerTicketInfo = QStringLiteral("old-ticket");
    analysis.outcome.ticket.submit.seatTypes.append(
        { QStringLiteral("张三"), QLatin1Char('M') });
    // 选中车次行：字段下标由 core 的 TrainInfoEnum 定义。
    QStringList row;
    row.resize(ETRAININFOMAX);
    row[ESTATIONTRAINCODE] = QStringLiteral("G2");
    row[ETRAINNO] = QStringLiteral("G2");
    row[ESECRETSTR] = QStringLiteral("secret");
    row[EYPINFO] = QStringLiteral("yp");
    analysis.availableTrain.append(row);

    const core::analysis::FlowCommands commands =
        core::analysis::buildFlowCommands(analysis, request);
    QVERIFY(commands.hasSubmit);
    QCOMPARE(commands.generation, quint64(11));
    QCOMPARE(commands.submitDraft.trainCode, QStringLiteral("G2"));
    QCOMPARE(commands.submitDraft.date, QStringLiteral("2026-12-20"));
    QCOMPARE(commands.submitDraft.secretStr, QStringLiteral("secret"));
    QCOMPARE(commands.submitSeatType, QLatin1Char('M'));
    QCOMPARE(commands.submitSeats, QStringLiteral("6A"));
    QCOMPARE(commands.submitBedLow, 2);
    QCOMPARE(commands.submitBedMiddle, 3);
    QCOMPARE(commands.submitBedHigh, 4);
    QVERIFY(!commands.hasCandidateEntry);
    QVERIFY(!commands.hasMidStationRequery);

    // 冻结快照里没有席别时，选座回落为空——不会回读界面。
    request.seatChoices.clear();
    const core::analysis::FlowCommands noSeat =
        core::analysis::buildFlowCommands(analysis, request);
    QVERIFY(noSeat.hasSubmit);
    QVERIFY(noSeat.submitSeats.isEmpty());
    QCOMPARE(noSeat.submitBedLow, 0);
}

void FlowTest::midStationRequeryAllowedWhenNoTicketAttempted()
{
    core::analysis::TicketQueryAnalysis analysis;
    core::analysis::AnalysisRequest request;
    request.grabMode = true;
    request.requeryMidStation = true;
    request.ticketSnapshot.context.grabSetting.queryMidStation = true;
    // 无票：canBooking==0 → wantTicket=false → ticketAttempted=false
    QVERIFY(!analysis.outcome.ticketAttempted);
    const core::analysis::FlowCommands commands =
        core::analysis::buildFlowCommands(analysis, request);
    QVERIFY(commands.hasMidStationRequery);
    QVERIFY(!commands.hasSubmit);

    // 非抢票或关闭沿途补查时绝不补查。
    request.grabMode = false;
    QVERIFY(!core::analysis::buildFlowCommands(analysis, request).hasMidStationRequery);
    request.grabMode = true;
    request.requeryMidStation = false;
    QVERIFY(!core::analysis::buildFlowCommands(analysis, request).hasMidStationRequery);
}

void FlowTest::midStationMessageUsesAbsoluteStationCounts()
{
    net::MidStationNotice notice;
    notice.trainCode = QStringLiteral("G1");
    notice.fromStation = QStringLiteral("北京南");
    notice.toStation = QStringLiteral("上海虹桥");
    notice.midStation = QStringLiteral("济南西");
    notice.seats.append(qMakePair(QStringLiteral("二等座"), 5));

    notice.extraStations = -3;
    const QString buyLonger = app::midStationMessage(notice);
    QVERIFY(buyLonger.contains(QStringLiteral("多买 3 站")));
    QVERIFY(!buyLonger.contains(QStringLiteral("-3")));

    notice.extraStations = 2;
    const QString buyShort = app::midStationMessage(notice);
    QVERIFY(buyShort.contains(QStringLiteral("补票 2 站")));
}

QTEST_MAIN(FlowTest)
#include "tst_flows.moc"
