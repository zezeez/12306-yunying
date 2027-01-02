#include <QApplication>
#include <QAbstractButton>
#include <QAccessible>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QFont>
#include <QLibraryInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMediaPlayer>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QPushButton>
#include <QHeaderView>
#include <QTableView>
#include <QStandardItemModel>
#include <QGroupBox>
#include <QHelpEvent>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QChartView>
#include <QLineSeries>
#include <QValueAxis>
#include <QRadioButton>
#include <QSpinBox>
#include <QTimeEdit>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTranslator>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtTest>

#include <memory>

#include "app/presentation/musiccontroller.h"
#include "app/services/qti18n.h"
#include "app/services/theme.h"
#include "app/views/delegates/buttondelegate.h"
#include "app/state/selectionmodel.h"
#include "app/presentation/traintablecontroller.h"
#include "app/views/traintablecolumn.h"
#include "app/views/widgets/traintablewidget.h"
#include "app/views/dialogs/logindialog.h"
#include "app/views/dialogs/passengerdialog.h"
#include "app/views/dialogs/seatdialog.h"
#include "app/views/dialogs/selltimequerydialog.h"
#include "app/charts/linechart.h"
#include "app/charts/barchart.h"
#include "app/views/dialogs/frozentraindialog.h"
#include <QTableWidget>
#include "app/views/widgets/dpiaware.h"
#include "app/presentation/station_completion_index.h"
#include "app/views/dialogs/seattypedialog.h"
#include "app/views/dialogs/trainnodialog.h"
#include "app/views/dialogs/settings/cdnsettingspage.h"
#include "app/views/dialogs/settings/grabsettingspage.h"
#include "app/views/dialogs/settings/paysettingspage.h"
#include <QScrollArea>
#include "app/views/widgets/customlabel.h"
#include "app/views/widgets/doublelistwidget.h"
#include "app/views/widgets/querypanel.h"
#include "app/views/widgets/selectionpanel.h"
#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/domain/pay_setting.h"
#include "core/domain/grab_setting.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/domain/passenger.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_description.h"
#include "core/domain/train_fields.h"
#include "core/selection/train_row.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/log/log_bus.h"
#include "core/protocol/saletime.h"
#include "net/contracts/cdn_apply_result.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ifrozentrainservice.h"
#include "net/contracts/isaletimeservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/transport/networkexecutor.h"
#include "../fakes.h"

// 键语义走模板适配层，控件本身不认识任何业务类型。
using TrainKeys = DoubleListKeyAdapter<core::TrainIdentifyKey>;
using PassengerKeys = DoubleListKeyAdapter<core::Passenger>;

// ILoginService 的最小假实现：只提供信号接线所需元对象，命令入口都是空操作。
class FakeLoginServiceForWidgetsTest : public ILoginService
{
    Q_OBJECT
public:
    void initLoginCookie() override {}
    void getLoginConf() override {}
    void onLogin() override {}
    void onSmsVerificationLogin(const QString &) override {}
    void createQrCode() override {}
    void pauseQrPolling() override {}
    void resumeQrPolling() override {}
    void exitQrPolling() override {}
    void sendSmsRequest(const QString &) override {}
    void logout() override {}
    void reportSessionLost() override {}
    core::loginflow::LoginFlowState loginFlowState() const override
    {
        return core::loginflow::LoginIdle;
    }
};

// IQueryService 的最小假实现：记录起售时间链路的代次与冻结站码，便于断言。
class FakeQueryServiceForWidgetsTest : public IQueryService
{
    Q_OBJECT
public:
    void leftTicketInit() override {}
    void preconnectTicketHost() override {}
    void queryTicket(const core::analysis::AnalysisRequest &) override {}
    bool tryBeginTicketQuery() override { return false; }
    void cancelTicketQuery() override {}
    bool isTicketQueryInFlight() const override { return false; }
    void queryTrainStopStation(const QList<QString> &, QUERYTYPE) override {}
    void restartMidStationQuery(const QList<core::TrainIdentifyKey> &,
                                const QMap<QString, QString> &,
                                const QList<QString> &, int) override {}
};

// 起售时间子域的测试替身（接口拆分后独立于 FakeQueryServiceForWidgetsTest）。
class FakeSaleTimeServiceForWidgetsTest : public ISaleTimeService
{
public:
    quint64 lastScNameGeneration = 0;
    quint64 lastCatalogGeneration = 0;
    quint64 lastLcTimeGeneration = 0;
    QString lastLcTimeCode;

    void queryScName(const QString &, quint64 generation) override
    {
        lastScNameGeneration = generation;
    }
    void queryAllCacheSaleTime(quint64 generation) override
    {
        lastCatalogGeneration = generation;
    }
    void queryLcTime(const QString &staCode, const QString &, quint64 generation) override
    {
        lastLcTimeCode = staCode;
        lastLcTimeGeneration = generation;
    }
};

// 冻结车次子域的测试替身（接口拆分后独立于 FakeQueryServiceForWidgetsTest）。
class FakeFrozenTrainServiceForWidgetsTest : public IFrozenTrainService
{
public:
    void requestFrozenTrainSnapshot() override { ++frozenSnapshotRequests; }
    void removeFrozenTrains(const QList<core::TrainIdentifyKey> &keys) override
    {
        removedFrozenKeys.append(keys);
    }
    void clearFrozenTrains() override { ++clearFrozenCalls; }

    int frozenSnapshotRequests = 0;
    QList<core::TrainIdentifyKey> removedFrozenKeys;
    int clearFrozenCalls = 0;
};

namespace {

const QString kFrom = QStringLiteral("北京");
const QString kTo = QStringLiteral("上海");

core::TrainChoice makeChoice(const QString &code, const QString &trainNo)
{
    core::TrainChoice choice;
    choice.code = code;
    choice.from = kFrom;
    choice.to = kTo;
    choice.startTime = QStringLiteral("08:00");
    choice.arriveTime = QStringLiteral("12:00");
    choice.duration = QStringLiteral("04:00");
    choice.trainNo = trainNo;
    return choice;
}

QList<core::TrainIdentifyKey> keysOf(const QStringList &codes)
{
    QList<core::TrainIdentifyKey> keys;
    for (const QString &code : codes) {
        keys.append(core::trainLabel(code, kFrom, kTo));
    }
    return keys;
}

QStringList trainCodes(const QList<core::TrainIdentifyKey> &keys)
{
    QStringList codes;
    for (const core::TrainIdentifyKey &key : keys) {
        codes.append(key.trainCode());
    }
    return codes;
}

QList<QPair<QString, core::TrainIdentifyKey> > contentOf(const QStringList &codes)
{
    QList<QPair<QString, core::TrainIdentifyKey> > content;
    for (const QString &code : codes) {
        content.append(qMakePair(code, core::trainLabel(code, kFrom, kTo)));
    }
    return content;
}

core::Passenger makePassenger(const QString &name, const QString &idNo,
                              const QString &type, const QString &typeName)
{
    core::Passenger p;
    p.passName = name;
    p.passIdNo = idNo;
    p.passType = type;
    p.passTypeName = typeName;
    return p;
}

void seedSelection(SelectionModel &model)
{
    for (int i = 1; i <= 3; ++i) {
        const QString code = QStringLiteral("G%1").arg(i);
        model.addKnownTrain(makeChoice(code, QStringLiteral("24000000") + code));
    }
    model.selectTrains(keysOf({QStringLiteral("G1"), QStringLiteral("G2"), QStringLiteral("G3")}));
}

// QSS 加载期的解析警告捕获（仅作用于 setStyleSheet 期间）。
QStringList g_qssWarnings;
void qssWarningHandler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    if (type == QtWarningMsg
        && (msg.contains(QStringLiteral("stylesheet"), Qt::CaseInsensitive)
            || msg.contains(QStringLiteral("Could not parse"), Qt::CaseInsensitive))) {
        g_qssWarnings.append(msg);
    }
}

} // namespace

class TstWidgets : public QObject
{
    Q_OBJECT
private slots:
    // 上移/下移只改顺序：必须发 listOrderChanged，不能发 listCountChanged；
    // 到头之后不再发。
    void reorderEmitsOrderChangedOnlyWhenMoved();
    // 上移/下移按钮不能停在构造时的禁用态：随右列选中行启用，点击真的改顺序。
    void reorderButtonsFollowRightSelection();
    // 用户排好的顺序要写回模型——抢票提交用的就是 trainList() 的顺序。
    void reorderWritesThroughToModel();
    // 外部灌入新车次触发按快照重绘时，要保留用户排好的顺序，不能被旧模型顺序改回去。
    void externalModelChangeKeepsUserOrder();
    // refreshList 只比较展示文本：文本相同的行原样保留（连键都不重设），
    // 文本变化时才 setText/setData（键随文本一起重写）；新行一定会被初始化。
    void setContentOnlyRewritesRowsWithChangedText();
    // 清单未选文案："未选择（可选 N）"，四项共用一条纯函数规则。
    void checklistUnselectedTextShowsCandidateTotal();
    // 选座/铺摘要：未选显示"未选择（可选 N）"且 N 随人数变化，已选显示 x/N。
    void seatTipsTextUnselectedAndTotalFollowsPassengers();
    // 两个曾经触发堆损坏的控件必须能构造/析构并挂进布局树。
    void multiAreaLabelConstructsAndOwnsLayout();
    void paySettingsPageBuildsIntoLayout();
    //  与第 11 条：CDN 设置页终态反馈、关闭态可测试与选中语义。
    void cdnSettingsPageStateAndTerminalFeedback();
    // 查询面板状态一致性。
    void autoRefreshRestorePublishesFactEvenWhileBlocked();
    void showPriceToggledSignalFollowsMenuAction();
    void clearingStationInputClearsBoundCode();
    // 目录晚到补齐三字码后同步缓存，回车/选补全不再误发 selectionChanged。
    void lateStationDirectoryDoesNotDuplicateSelectionChanged();
    // 回车查询空站守卫按输入框文本判断，不把"站名已填但三字码未就绪"误判成缺站。
    void enterQueryEmptyOtherStationMovesFocusWithoutQuery();
    // 会话切换时选座/席别弹窗与选择模型共同清空，不保留第二真相源。
    void seatDialogsRepaintFromModelOnSessionChange();
    // 乘车人条目按 Passenger::operator==（姓名+证件号+票种）判身份：
    // 同名不同证件、或同名同证件不同票种，都是两个人，搬移时不得互吞。
    void passengerItemsKeyedByIdentityNotName();
    // 对话框的 syncSelection 必须把 Passenger 写进选择模型：同名不同票种
    // 是两个人，顺序变化也要写回（提交按选中顺序）。
    void passengerSyncWritesPassengersToModel();
    void passengerForcedClearWorksUnderGrabLock();
    // 抢票冻结期所有用户搬移入口（含双击汇入的 moveCurrent/*All）必须
    // 成为 no-op；setContent 是纯渲染，冻结期仍可刷新，不被冻结误伤。
    void frozenDoubleListRejectsAllMutations();
    // 定时抢票载入时规范化哨兵日期/旧时间，并让子控件启用态与各自开关一致。
    void grabSettingsPageNormalizesLegacyDateAndEnabledStates();
    // 已选席别上移/下移必须写回选择模型与持久化配置。
    void seatTypeOrderChangeWritesModelAndConfig();
    // 时间段优先设置不得被初始值覆盖，且仅在规则激活时可编辑。
    void trainNoDialogRestoresTimeWindowWithoutReset();
    // 抢票开始 → 轮询 → 停止后，主查询按钮恢复 enabled 与“查询”文案。
    void grabPollingClearedWhenGrabStops();
    // 短信倒计时中返回密码登录，再进入验证码阶段时按钮不得停在旧数字且永久禁用。
    void smsBackDuringCountdownRestoresButtonOnReentry();
    // reset() 同样要停掉倒计时并清掉残留的短信输入与错误提示。
    void smsResetClearsCountdownAndStaleFields();
    // 自动刷新跳过站名编辑，且按已提交条件查询、不提交草稿。
    void autoRefreshSkipsStationEditingAndKeepsCommittedCondition();
    // 起售时间查询代次保护，迟到回包/失败不改写新一轮，站码快照冻结。
    void saleTimeQueryGenerationGuardsLateReplies();
    // 扫码面板四态、刷新入口与忙碌中禁止切页签。
    void qrPanelFourStatesAndBusyTabSwitch();
    // 手动提交校验失败聚焦出错框 + 发 Toast；被动编辑标红不抢焦点。
    void validationSubmitFocusesFieldWithoutStealingOnEdit();
    // 六箭头按钮 #iconButton 28×28 + 空列表占位 + 方向键移动/排序。
    void doubleListArrowButtonsAndKeyboardShortcuts();
    // ElidedLabel 提示同时含完整文本与说明。
    void elidedLabelTooltipKeepsFullTextWithHint();
    // 摘要 ToolTip 显示当前摘要、票价摘要角色同步更新、配色按余票状态且切模式同步。
    void summaryTooltipRolesAndColorStayInSync();
    void trainTableRowReuseKeepsUnchangedRows();
    // 筛选全隐藏占位与区间真无车占位区分，且带可调用的“调整筛选”链接。
    void filterAllHiddenShowsAdjustPlaceholder();
    // 内嵌时延图 Esc 不隐藏图表；单采样点显示标记点且横轴两侧留白。
    void lineChartEmbeddedEscDoesNotHideAndSinglePointVisible();
    void frozenTrainDialogRendersUnfreezesAndPreservesSelection();
    // 补全弹层显式选中首行；Enter 提交并发起查询，Esc 只关弹层，Tab 提交并转焦点。
    void completerPopupEnterEscTabBehave();
    // 选座切席别/清空同步座位图标、selected 属性与无障碍描述；按钮改“完成”。
    void seatVisualSyncAcrossTypeSwitchAndClear();
    // 四个即时生效选择弹窗不再写“确定”，均有 settingsHint 提示且提供“完成”。
    void selectionDialogsUseInstantEffectWording();
    // 抢票页“接受增开列车（抢票）”归在抢票范围分组并标明作用域。
    void grabAcceptNewTrainSeparatedIntoScopeGroup();
    void fixedTimeOptimizeGroupRadioButtonsAreExclusiveAndHaveTooltips();
    void silentCarModeRadioButtonsAreExclusiveAndPersist();
    void qtTranslatorLoadFromDirAndMissingDirReturnsNull();
    void tableRefreshSelectionRemapAndSortStayConsistent();
    void selectionPanelInteractiveSummariesButtonsAndPush();
    void applyShowTypeKeepsInvalidRowsIntact();
    void paySettingsPageBankNamesAndCurrentTitleSync();
    void seatCandidateFlipRefreshesColorInWriteRow();
    void lineChartHidesEmptyLegendByDefault();
    void completerPopupMinWidthAndNoMatchPlaceholder();
    void sellTimeDialogPresentationAndRelayHourBoundary();
    void tableSortMigratesWhenColumnHiddenAndKnownTrainsReplaced();
    void queryPanelCompactMoreMenuIncludesExtraActionAndSyncsEnabled();
    void selectionSummaryPreservesTrainOrderAndBrackets();
    void buttonDelegateTooltipsAndHoverPressedSelectedColorsWork();
    void payMultiAreaLabelSelectionSyncsPropertyAndAccessibility();
    void selectionDialogsShowGrabLockHintAndStrategyNextRoundTooltips();
    // 首次启动未播放音乐时不得预加载音源或弹出播放失败提示。
    void musicControllerStaysSilentUntilPlaybackRequested();
    // QSS 资源在控件测试中加载且无解析警告，关键 ID/无障碍/DPI 契约成立。
    void qssLoadsKeySelectorsWithoutParseWarnings();
    // 时延图左新（0）右旧（8）、Y 水平网格、摘要与最大值定标。
    void lineChartReverseAxisGridSummaryAndCap();
    // CDN 无选中节点时阻断应用、请求期间按钮禁用、状态语义色。
    void cdnSettingsPageStatusAndEmptyApplyBlocked();
    // 下拉切换只是「待选」，已应用节点只由「应用节点」按钮改写。
    void cdnSelectionStaysPendingUntilApplied();
    // 位置回包按 IP→索引哈希直达条目更新。
    void cdnLocationUpdateHitsComboByIndex();
    void cdnLocationDeferredUntilSwitchEnabledWhenStartupOff();
    // 应用终态回传——页面必须渲染真实状态而非固定「已提交成功」。
    void cdnApplyResultRendersRealTerminalState();
    // DPI 尺寸钳制纯函数与无障碍 Alert 事件。
    void dpiClampPixelsAndAccessibleAlert();
    // 暗色 QSS 变体随包分发、主题模式换算往返一致、applyTheme 切换生效。
    void darkThemeResourceAndApplySwitch();
};

void TstWidgets::reorderEmitsOrderChangedOnlyWhenMoved()
{
    DoubleListWidget list;
    TrainKeys::install(&list);
    TrainKeys::setContent(&list, QList<QPair<QString, core::TrainIdentifyKey> >(),
                          contentOf({QStringLiteral("G1"), QStringLiteral("G2"), QStringLiteral("G3")}));

    QSignalSpy countSpy(&list, &DoubleListWidget::listCountChanged);
    QSignalSpy orderSpy(&list, &DoubleListWidget::listOrderChanged);

    // 顶行上移：没有可移动的目标，保持静默。
    list.setRightCurrentRow(0);
    list.moveRightItemUp();
    QCOMPARE(countSpy.count(), 0);
    QCOMPARE(orderSpy.count(), 0);

    // 第二行上移：顺序变了，计数没变。
    list.setRightCurrentRow(1);
    list.moveRightItemUp();
    QCOMPARE(countSpy.count(), 0);
    QCOMPARE(orderSpy.count(), 1);
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(&list)),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));

    // 下移同理；到底部后不再广播。
    list.setRightCurrentRow(1);
    list.moveRightItemDown();
    QCOMPARE(orderSpy.count(), 2);
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(&list)),
             QStringList({QStringLiteral("G2"), QStringLiteral("G3"), QStringLiteral("G1")}));
    // 当前项现在已在底部，再下移不改变顺序。
    list.moveRightItemDown();
    QCOMPARE(orderSpy.count(), 2);
}

void TstWidgets::reorderButtonsFollowRightSelection()
{
    DoubleListWidget list;
    TrainKeys::install(&list);
    TrainKeys::setContent(&list, QList<QPair<QString, core::TrainIdentifyKey> >(),
                          contentOf({QStringLiteral("G1"), QStringLiteral("G2"),
                                     QStringLiteral("G3")}));

    QPushButton *up = nullptr;
    QPushButton *down = nullptr;
    const QList<QPushButton *> buttons = list.findChildren<QPushButton *>();
    for (QPushButton *button : buttons) {
        if (button->accessibleName() == QStringLiteral("上移")) {
            up = button;
        } else if (button->accessibleName() == QStringLiteral("下移")) {
            down = button;
        }
    }
    QVERIFY(up != nullptr);
    QVERIFY(down != nullptr);

    // 中间行两个方向都可用；顶行只能下移，底行只能上移。
    list.setRightCurrentRow(1);
    QVERIFY(up->isEnabled());
    QVERIFY(down->isEnabled());
    list.setRightCurrentRow(0);
    QVERIFY(!up->isEnabled());
    QVERIFY(down->isEnabled());
    list.setRightCurrentRow(2);
    QVERIFY(up->isEnabled());
    QVERIFY(!down->isEnabled());

    // 按钮点击必须真的搬动条目并广播顺序变化（回归点：按钮曾被永久禁用）。
    list.setRightCurrentRow(1);
    QSignalSpy orderSpy(&list, &DoubleListWidget::listOrderChanged);
    up->click();
    QCOMPARE(orderSpy.count(), 1);
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(&list)),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"),
                          QStringLiteral("G3")}));
    QVERIFY(!up->isEnabled()); // 已被移到顶行

    // 冻结期两个按钮都禁用，解冻后按当前行恢复。
    list.setDisableEdit();
    QVERIFY(!up->isEnabled());
    QVERIFY(!down->isEnabled());
    list.setEnableEdit();
    QVERIFY(!up->isEnabled());
    QVERIFY(down->isEnabled());
}

void TstWidgets::reorderWritesThroughToModel()
{
    SelectionModel model;
    seedSelection(model);

    ConfigData config;
    core::ConfigService configService;
    TrainNoDialog dialog(&model, &config, configService);
    dialog.setUp();

    DoubleListWidget *list = dialog.findChild<DoubleListWidget *>();
    QVERIFY(list != nullptr);
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(list)),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2"), QStringLiteral("G3")}));

    // 把 G2 上移到第一位。listOrderChanged → syncSelection 写回模型。
    list->setRightCurrentRow(1);
    list->moveRightItemUp();

    QCOMPARE(trainCodes(model.trainList()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(list)), trainCodes(model.trainList()));
}

void TstWidgets::externalModelChangeKeepsUserOrder()
{
    SelectionModel model;
    seedSelection(model);

    ConfigData config;
    core::ConfigService configService;
    TrainNoDialog dialog(&model, &config, configService);
    dialog.setUp();

    DoubleListWidget *list = dialog.findChild<DoubleListWidget *>();
    QVERIFY(list != nullptr);

    list->setRightCurrentRow(1);
    list->moveRightItemUp();
    QCOMPARE(trainCodes(model.trainList()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));

    // 外部来源灌入新车次：模型广播一次，对话框按快照重绘。
    QSignalSpy changes(&model, &SelectionModel::selectionChanged);
    model.addKnownTrain(makeChoice(QStringLiteral("G4"), QStringLiteral("24000000G4")));
    QCOMPARE(changes.count(), 1);

    // 重绘不能把模型里的旧顺序带回来，也不能反过来再写一次模型。
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(list)),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));
    QCOMPARE(trainCodes(model.trainList()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));
    QCOMPARE(changes.count(), 1);
}

void TstWidgets::setContentOnlyRewritesRowsWithChangedText()
{
    DoubleListWidget list;
    TrainKeys::install(&list);
    const QList<QPair<QString, core::TrainIdentifyKey> > empty;

    // 首灌：新 item 文本为空，必须写入文本与键。
    TrainKeys::setContent(&list, empty,
                          contentOf({QStringLiteral("G1"), QStringLiteral("G2")}));
    QCOMPARE(list.rightListContent(),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(&list)),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));

    // 文本相同、键不同：只认文本，跳过整行——新键不写入，旧键保留。
    QList<QPair<QString, core::TrainIdentifyKey> > sameTextNewKeys;
    sameTextNewKeys.append(qMakePair(QStringLiteral("G1"),
                                     core::trainLabel(QStringLiteral("G8"), kFrom, kTo)));
    sameTextNewKeys.append(qMakePair(QStringLiteral("G2"),
                                     core::trainLabel(QStringLiteral("G7"), kFrom, kTo)));
    TrainKeys::setContent(&list, empty, sameTextNewKeys);
    QCOMPARE(list.rightListContent(),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(&list)),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));

    // 文本变化的行：文本与键一起重写；文本相同的行保持原样。
    QList<QPair<QString, core::TrainIdentifyKey> > oneTextChanged;
    oneTextChanged.append(qMakePair(QStringLiteral("G9"),
                                    core::trainLabel(QStringLiteral("G9"), kFrom, kTo)));
    oneTextChanged.append(qMakePair(QStringLiteral("G2"),
                                    core::trainLabel(QStringLiteral("G7"), kFrom, kTo)));
    TrainKeys::setContent(&list, empty, oneTextChanged);
    QCOMPARE(list.rightListContent(),
             QStringList({QStringLiteral("G9"), QStringLiteral("G2")}));
    QCOMPARE(trainCodes(TrainKeys::rightListKeys(&list)),
             QStringList({QStringLiteral("G9"), QStringLiteral("G2")}));
}

void TstWidgets::checklistUnselectedTextShowsCandidateTotal()
{
    // 乘车人/车次/席别/选座未选时共用"未选择（可选 N）"，N 为该候选项总数。
    QCOMPARE(SelectionPanel::checklistUnselectedText(0), QStringLiteral("未选择（可选 0）"));
    QCOMPARE(SelectionPanel::checklistUnselectedText(3), QStringLiteral("未选择（可选 3）"));
    QCOMPARE(SelectionPanel::checklistUnselectedText(12), QStringLiteral("未选择（可选 12）"));
}

void TstWidgets::seatTipsTextUnselectedAndTotalFollowsPassengers()
{
    // 未选座：显示"未选择（可选 N）"，N 即乘车人数，人数变化时文案跟着变。
    QCOMPARE(SelectionPanel::seatTipsText(0, 0), QStringLiteral("未选择（可选 0）"));
    QCOMPARE(SelectionPanel::seatTipsText(0, 3), QStringLiteral("未选择（可选 3）"));
    QCOMPARE(SelectionPanel::seatTipsText(0, 5), QStringLiteral("未选择（可选 5）"));

    // 已选座：显示"已选 x/N"，x 为已选座位、N 仍为乘车人数。
    QCOMPARE(SelectionPanel::seatTipsText(2, 3), QStringLiteral("已选 2/3"));
    QCOMPARE(SelectionPanel::seatTipsText(5, 5), QStringLiteral("已选 5/5"));
}

void TstWidgets::multiAreaLabelConstructsAndOwnsLayout()
{
    // 值语义布局曾被 addLayout 交给 Qt 树导致堆损坏；这里构造、show/hide、
    // 挂进父布局再析构，覆盖所有权全路径（ASan/CRT 下改动会当场崩）。
    auto *label = new MultiAreaLabel(nullptr, 12, 64, 64);
    QVERIFY(label->layout() != nullptr);
    QCOMPARE(label->areaCount(), 12);
    label->setAreaSelected(3);
    QCOMPARE(label->areaSelected(), 3);

    QWidget host;
    auto *layout = new QVBoxLayout(&host);
    layout->addWidget(label); // 把整个 widget 交给布局树，不抽内部 layout。
    label->show();
    label->hide();
    host.show();
    // host 析构时按 Qt 父树回收 label 及其内部布局；构造-析构一次不崩即契约成立。
    QCOMPARE(layout->count(), 1);
}

void TstWidgets::paySettingsPageBuildsIntoLayout()
{
    ConfigData config;
    core::ConfigService service;
    QTabWidget tabs;
    app::PaySettingsPage page(service, &config);
    page.build(&tabs);
    // build() 把整页作为一个 QWidget 加进 tab，页内 MultiAreaLabel 由父树管理。
    QCOMPARE(tabs.count(), 1);
    QWidget *pageWidget = tabs.widget(0);
    QVERIFY(pageWidget != nullptr);
    QVERIFY(pageWidget->layout() != nullptr);

    // 选择框宽度必须贴合图片本身（图片 130x52 + 各侧留白），不得随网格列宽横向拉宽。
    MultiAreaLabel *mlabel = pageWidget->findChild<MultiAreaLabel *>(QStringLiteral("payMethodAreas"));
    QVERIFY(mlabel != nullptr);
    const QList<CheckedLabel *> cards = mlabel->findChildren<CheckedLabel *>();
    QCOMPARE(cards.size(), EPAYMETHODMAX);
    for (CheckedLabel *card : cards) {
        const QPixmap pm = card->pixmap();
        QVERIFY(!pm.isNull());
        QCOMPARE(card->width(), pm.width() + 16);
        QCOMPARE(card->height(), pm.height() + 16);
        QCOMPARE(card->minimumSize(), card->maximumSize());
    }
}

void TstWidgets::cdnSettingsPageStateAndTerminalFeedback()
{
    ConfigData config;
    core::ConfigService service;
    // 测试隔离：ConfigService 背后是 QSettings，清掉 CDN 键避免上一次运行残留选中节点。
    service.remove(core::kCdnProxySelectedIp);
    service.remove(core::kCdnProxyEnabled);
    service.remove(core::kCdnProxyIpList);
    QTabWidget tabs;
    app::CdnSettingsPage page(service, &config, nullptr);
    page.build(&tabs);
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);

    QCheckBox *enableCb = root->findChild<QCheckBox *>();
    QComboBox *ipCombo = root->findChild<QComboBox *>(QStringLiteral("cdnNodeCombo"));
    QPlainTextEdit *ipEdit = root->findChild<QPlainTextEdit *>();
    QVERIFY(enableCb != nullptr && ipCombo != nullptr && ipEdit != nullptr);
    QPushButton *testPb = nullptr;
    QPushButton *applyPb = nullptr;
    for (QPushButton *pb : root->findChildren<QPushButton *>()) {
        if (pb->text() == QStringLiteral("测试节点")) {
            testPb = pb;
        } else if (pb->text() == QStringLiteral("应用节点")) {
            applyPb = pb;
        }
    }
    QVERIFY(testPb != nullptr && applyPb != nullptr);
    // hint 用 settingsHint，摘要与测试结果分别用 cdnSummary / cdnTestResult 语义 objectName。
    QVERIFY(root->findChild<QLabel *>(QStringLiteral("settingsHint")) != nullptr);
    QVERIFY(root->findChild<QLabel *>(QStringLiteral("cdnSummary")) != nullptr);
    QLabel *result = root->findChild<QLabel *>(QStringLiteral("cdnTestResult"));
    QVERIFY(result != nullptr);

    // 默认关闭态仍可编辑、测试；按钮可用，不会出现「输入全禁用但按钮可点」的死路。
    QVERIFY(!enableCb->isChecked());
    QVERIFY(ipEdit->isEnabled() && testPb->isEnabled() && applyPb->isEnabled());

    QSignalSpy changed(&page, &app::CdnSettingsPage::cdnConfigChanged);
    QSignalSpy testReq(&page, &app::CdnSettingsPage::cdnTestRequested);
    QSignalSpy enabledFromOff(&page, &app::CdnSettingsPage::cdnEnabledFromOff);

    ipEdit->setPlainText(QStringLiteral("1.2.3.4"));
    testPb->click();
    QCOMPARE(testReq.size(), 1);
    QCOMPARE(changed.size(), 0);
    QCOMPARE(service.value(core::kCdnProxyEnabled, true).toBool(), false);

    // 空结果与全部重复都必须写终态，不能停在「正在获取…」。
    page.appendDnsAddresses(QStringList());
    QVERIFY(result->text().contains(QStringLiteral("未获取到节点")));
    page.appendDnsAddresses({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") });
    QVERIFY(result->text().contains(QStringLiteral("新增 2 个")));
    // 自动选中只是「待选」，不改写「已应用节点」。
    QCOMPARE(service.value(core::kCdnProxySelectedIp).toString(), QString());
    QCOMPARE(ipCombo->currentData().toString(), QStringLiteral("1.2.3.4"));
    QCOMPARE(changed.size(), 0);
    page.appendDnsAddresses({ QStringLiteral("1.2.3.4") });
    QVERIFY(result->text().contains(QStringLiteral("均已在列表中")));

    // 第 11 条 + ：没有已应用节点时自动选中首条新节点；已应用节点不被顶掉，
    // 且任何自动选中都不落盘。
    page.appendDnsAddresses({ QStringLiteral("9.9.9.9") });
    QCOMPARE(service.value(core::kCdnProxySelectedIp).toString(), QString());
    QCOMPARE(ipCombo->currentData().toString(), QStringLiteral("9.9.9.9"));
    QCOMPARE(changed.size(), 0);
    // 下拉切换同样只改待选状态，生效统一由「应用节点」触发。
    ipCombo->setCurrentIndex(0);
    QCOMPARE(service.value(core::kCdnProxySelectedIp).toString(), QString());
    QCOMPARE(changed.size(), 0);
    applyPb->click();
    // 只有点击「应用节点」才把选中节点写成「已应用节点」。
    QCOMPARE(service.value(core::kCdnProxySelectedIp).toString(), QStringLiteral("1.2.3.4"));
    QCOMPARE(changed.size(), 0); // 关闭态只保存配置
    QCOMPARE(service.value(core::kCdnProxyEnabled, true).toBool(), false);

    enableCb->setChecked(true);
    QCOMPARE(service.value(core::kCdnProxyEnabled, false).toBool(), true);
    QCOMPARE(changed.size(), 1);
    QCOMPARE(enabledFromOff.size(), 1);

    // 无可用节点时勾选启用必须回滚，避免复选框与配置分叉。
    service.setValue(core::kCdnProxySelectedIp, QString());
    enableCb->setChecked(false);
    QCOMPARE(changed.size(), 2);
    enableCb->setChecked(true);
    QVERIFY(!enableCb->isChecked());
    QCOMPARE(service.value(core::kCdnProxyEnabled, true).toBool(), false);
    QCOMPARE(changed.size(), 2);
}

namespace {

// QueryPanel 测试夹具：提供已装载的 ConfigData、车站目录与配置服务。
struct QueryPanelFixture {
    ConfigData config;
    StationDirectory directory;
    core::LogBus log;
    // 先建 AppConfig 单例，setStationCodes 才有活模型可改（ 断言需要）。
    core::ConfigService service;
    app::QueryPanel panel;

    QueryPanelFixture()
        : service()
        , panel(&config, &directory, &log, service, nullptr)
    {
        (void)AppConfig::instance();
    }
};

} // namespace

void TstWidgets::autoRefreshRestorePublishesFactEvenWhileBlocked()
{
    QueryPanelFixture f;
    QSignalSpy changed(&f.panel, &app::QueryPanel::autoRefreshChanged);
    // 恢复配置走 QSignalBlocker 抑制 toggled；修复后 setAutoRefresh 必须
    // 显式发一次事实，MainWindow 的定时器才会被启动。
    f.panel.setAutoRefresh(true, 15);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).toBool(), true);
    QCOMPARE(changed.at(0).at(1).toInt(), 15);
    // 关闭也要发事实。
    f.panel.setAutoRefresh(false, 15);
    QCOMPARE(changed.count(), 2);
    QCOMPARE(changed.at(1).at(0).toBool(), false);
}

void TstWidgets::showPriceToggledSignalFollowsMenuAction()
{
    QueryPanelFixture f;
    QSignalSpy toggled(&f.panel, &app::QueryPanel::showTypeToggled);
    // 菜单「更多→显示票价」通过 setChecked 翻转按钮；修复后按钮接的是
    // toggled，setChecked 会产生信号，业务处理器 showTypeToggled 得以执行。
    QPushButton *button = f.panel.widget()->findChild<QPushButton *>(
        QStringLiteral("displayToggle"));
    QVERIFY(button != nullptr);
    QVERIFY(!button->isChecked());
    button->setChecked(true);
    QCOMPARE(toggled.count(), 1);
    button->setChecked(false);
    QCOMPARE(toggled.count(), 2);
}

void TstWidgets::clearingStationInputClearsBoundCode()
{
    QueryPanelFixture f;
    // 目录就绪 + 模型里有旧三字码：清空输入框必须把码也清掉并发事实，
    // 否则 queryTicket 会按旧 staFromCode 发查询。
    f.directory.codeByName.insert(QStringLiteral("北京"), QStringLiteral("VAP"));
    f.service.setStationCodes(QStringLiteral("VAP"), QStringLiteral("SHH"));
    QCOMPARE(AppConfig::instance().data().getUserConfig().staFromCode,
             QStringLiteral("VAP"));

    QSignalSpy selectionChanged(&f.panel, &app::QueryPanel::selectionChanged);
    QLineEdit *fromEdit = f.panel.widget()->findChild<QLineEdit *>();
    QVERIFY(fromEdit != nullptr);
    fromEdit->setText(QString());
    fromEdit->editingFinished();
    QCOMPARE(AppConfig::instance().data().getUserConfig().staFromCode, QString());
    QVERIFY(selectionChanged.count() >= 1);
}

void TstWidgets::lateStationDirectoryDoesNotDuplicateSelectionChanged()
{
    QueryPanelFixture f;
    f.config.userConfig.staFromName = QStringLiteral("北京");
    f.config.userConfig.staToName = QStringLiteral("上海");
    // 启动期目录未就绪：restoreFromConfig 把三字码置空，缓存也为空。
    f.panel.restoreFromConfig();
    QCOMPARE(AppConfig::instance().data().getUserConfig().staFromCode, QString());

    QSignalSpy changed(&f.panel, &app::QueryPanel::codesResolved);
    f.directory.codeByName.insert(QStringLiteral("北京"), QStringLiteral("VAP"));
    f.directory.codeByName.insert(QStringLiteral("上海"), QStringLiteral("SHH"));
    f.panel.installCompleters(f.directory);
    QCOMPARE(AppConfig::instance().data().getUserConfig().staFromCode, QStringLiteral("VAP"));
    QCOMPARE(changed.count(), 1);

    QLineEdit *fromEdit = f.panel.widget()->findChild<QLineEdit *>();
    QVERIFY(fromEdit != nullptr);
    QSignalSpy queryRequested(&f.panel, &app::QueryPanel::queryRequested);
    // 回车时 editingFinished 先触发 onFromEdited，再触发 returnPressed；
    // 缓存已同步，不能再误发 selectionChanged 清空主窗口结果表。
    fromEdit->editingFinished();
    QMetaObject::invokeMethod(fromEdit, "returnPressed");
    QCOMPARE(changed.count(), 1);
    QCOMPARE(queryRequested.count(), 1);
}

void TstWidgets::enterQueryEmptyOtherStationMovesFocusWithoutQuery()
{
    QueryPanelFixture f;
    f.config.userConfig.staFromName = QStringLiteral("北京");
    f.panel.restoreFromConfig();
    f.panel.widget()->show();

    CompleteEdit *fromEdit =
        f.panel.widget()->findChild<CompleteEdit *>(QStringLiteral("fromStationEdit"));
    CompleteEdit *toEdit =
        f.panel.widget()->findChild<CompleteEdit *>(QStringLiteral("toStationEdit"));
    QVERIFY(fromEdit != nullptr && toEdit != nullptr);
    QCOMPARE(toEdit->text(), QString());

    QSignalSpy queryRequested(&f.panel, &app::QueryPanel::queryRequested);
    fromEdit->setFocus();
    QMetaObject::invokeMethod(fromEdit, "returnPressed");
    QCOMPARE(queryRequested.count(), 0);
    // 焦点跳转在离屏/无窗口管理器环境下不稳定，这里只锁守卫的发查询语义。

    // 补齐到达站文本（即使目录未就绪、三字码仍为空）后回车应正常发查询。
    toEdit->setText(QStringLiteral("上海"));
    fromEdit->setFocus();
    QMetaObject::invokeMethod(fromEdit, "returnPressed");
    QCOMPARE(queryRequested.count(), 1);
}

void TstWidgets::seatDialogsRepaintFromModelOnSessionChange()
{
    ConfigData config;
    core::ConfigService service;
    core::LogBus log;
    net::NetworkExecutor executor;
    FakeQueryService query;
    FakeOrderFlowService orderFlow;
    SelectionPanel panel(&executor, &query, nullptr, &orderFlow, &config, service, nullptr);
    panel.setUp();

    SeatDialog *seat = panel.seatDialog();
    SeatTypeDialog *seatType = panel.seatTypeDialog();
    QVERIFY(seat != nullptr && seatType != nullptr);
    // 勾选二等座 1A 与铺位，并通过席别列表选中一项。
    ClickLabel *slot = seat->findChild<ClickLabel *>(QStringLiteral("seatSlot0"));
    QVERIFY(slot != nullptr);
    emit slot->clicked(-1, -1);
    QCOMPARE(panel.selection()->seatChoice(QLatin1Char('O')).seats, QStringLiteral("1A"));
    seatType->dListWidget->moveCurrentLeftItemToRight();
    QVERIFY(!panel.selection()->seatTypes().isEmpty());

    // 会话切换：模型与弹窗必须同时回到空态，之后点击座位不会回灌旧勾选。
    panel.clearForSessionChange();
    QVERIFY(panel.selection()->seatChoice(QLatin1Char('O')).seats.isEmpty());
    QVERIFY(panel.selection()->seatTypes().isEmpty());
    QCOMPARE(seat->getChoosedSeats(QLatin1Char('O')), QString());
    QCOMPARE(seat->selectedBedCount(), 0);
    QCOMPARE(seatType->dListWidget->rightListCount(), size_t(0));
    emit slot->clicked(-1, -1);
    QCOMPARE(panel.selection()->seatChoice(QLatin1Char('O')).seats, QStringLiteral("1A"));
}

void TstWidgets::passengerItemsKeyedByIdentityNotName()
{
    DoubleListWidget list;
    PassengerKeys::install(&list);

    // 三个"张三"：两个证件号、其中一人有成人票和学生票两种身份。
    const core::Passenger adult = makePassenger(
        QStringLiteral("张三"), QStringLiteral("110101199001010011"),
        QStringLiteral("1"), QStringLiteral("成人"));
    const core::Passenger student = makePassenger(
        QStringLiteral("张三"), QStringLiteral("110101199001010011"),
        QStringLiteral("3"), QStringLiteral("学生"));
    const core::Passenger other = makePassenger(
        QStringLiteral("张三"), QStringLiteral("110101199202020022"),
        QStringLiteral("1"), QStringLiteral("成人"));

    // 三个身份各异，展示串可能同名，但 KeyRole 各自携带不同的 Passenger。
    PassengerKeys::addLeftItem(&list, adult.displayName(), adult);
    PassengerKeys::addLeftItem(&list, student.displayName(), student);
    PassengerKeys::addLeftItem(&list, other.displayName(), other);
    QCOMPARE(list.leftListContent().size(), 3);
    QCOMPARE(PassengerKeys::leftListKeys(&list).size(), 3);

    // 把"学生张三"选到右侧：只搬走这一条，另两条"张三"留在左侧。
    PassengerKeys::addRightItem(&list, student.displayName(), student);
    QCOMPARE(PassengerKeys::leftListKeys(&list).size(), 2);
    QCOMPARE(PassengerKeys::rightListKeys(&list).size(), 1);
    QCOMPARE(PassengerKeys::rightListKeys(&list).first(), student);

    // 再把"学生张三"移回左侧：按身份找到同一条并搬回，不会吞掉别人。
    PassengerKeys::addLeftItem(&list, student.displayName(), student);
    QCOMPARE(PassengerKeys::leftListKeys(&list).size(), 3);
    QCOMPARE(PassengerKeys::rightListKeys(&list).size(), 0);

    const QList<core::Passenger> left = PassengerKeys::leftListKeys(&list);
    QVERIFY(left.contains(adult));
    QVERIFY(left.contains(student));
    QVERIFY(left.contains(other));
}

// 抢票锁定态下注销/会话失效必须强制清空上一账号名单，
// 否则解锁后一次箭头点击会把旧名单写回 SelectionModel。
void TstWidgets::passengerForcedClearWorksUnderGrabLock()
{
    SelectionModel model;
    ConfigData config;
    core::ConfigService configService;
    PassengerDialog dialog(nullptr, nullptr, &model, &config, configService);
    dialog.setUp();
    dialog.addSelectedPassenger(makePassenger(
        QStringLiteral("张三"), QStringLiteral("110101199001010011"),
        QStringLiteral("1"), QStringLiteral("成人")));
    QCOMPARE(dialog.candidateCount(), 1);

    dialog.enterGrabTicketMode();
    dialog.clearPassenger();
    QCOMPARE(dialog.candidateCount(), 1);  // 普通清空的编辑锁保护仍然生效
    dialog.clearPassengerForced();
    QCOMPARE(dialog.candidateCount(), 0);
    dialog.exitGrabTicketMode();
    QCOMPARE(dialog.candidateCount(), 0);  // 解锁后按模型复核，不残留旧名单
}

void TstWidgets::passengerSyncWritesPassengersToModel()
{
    SelectionModel model;
    ConfigData config;
    core::ConfigService configService;
    PassengerDialog dialog(nullptr, nullptr, &model, &config, configService);
    dialog.setUp();

    DoubleListWidget *list = dialog.dListWidget;
    QVERIFY(list != nullptr);

    const core::Passenger adult = makePassenger(
        QStringLiteral("张三"), QStringLiteral("110101199001010011"),
        QStringLiteral("1"), QStringLiteral("成人"));
    const core::Passenger student = makePassenger(
        QStringLiteral("张三"), QStringLiteral("110101199001010011"),
        QStringLiteral("3"), QStringLiteral("学生"));

    // 两个同名、同证件但票种不同的人：列表里的两条身份都必须进模型。
    dialog.addSelectedPassenger(adult);
    dialog.addSelectedPassenger(student);
    QCOMPARE(model.passengerItems().size(), 2);
    QVERIFY(model.passengerItems().at(0) == adult);
    QVERIFY(model.passengerItems().at(1) == student);
    // 展示串视图仍与失效场景：一致，摘要/抢票提示不用改。
    QCOMPARE(model.passengers(),
             QStringList({adult.displayName(), student.displayName()}));

    // 上移只发 listOrderChanged，也必须写回模型（顺序是提交顺序）。
    list->setRightCurrentRow(1);
    list->moveRightItemUp();
    QVERIFY(model.passengerItems().at(0) == student);
    QVERIFY(model.passengerItems().at(1) == adult);

    // 把学生移回未选：模型里只剩成人，身份仍然精确。
    dialog.addUnSelectedPassenger(student);
    QCOMPARE(model.passengerItems().size(), 1);
    QVERIFY(model.passengerItems().first() == adult);
}

void TstWidgets::frozenDoubleListRejectsAllMutations()
{
    DoubleListWidget list;
    TrainKeys::install(&list);
    TrainKeys::setContent(&list, contentOf({QStringLiteral("G1"), QStringLiteral("G2")}),
                          contentOf({QStringLiteral("G3")}));

    QSignalSpy countSpy(&list, &DoubleListWidget::listCountChanged);
    QSignalSpy orderSpy(&list, &DoubleListWidget::listOrderChanged);

    list.setDisableEdit();

    // 双击汇入的搬移、*All、排序、增删全部成为 no-op。
    list.setLeftCurrentRow(0);
    list.moveCurrentLeftItemToRight();
    list.moveCurrentLeftItemToRightAll();
    list.setRightCurrentRow(0);
    list.moveCurrentRightItemToLeft();
    list.moveCurrentRightItemToLeftAll();
    list.moveRightItemUp();
    list.moveRightItemDown();
    list.addLeftItem(QStringLiteral("G9"), Qt::MatchExactly);
    list.addRightItem(QStringLiteral("G8"), Qt::MatchExactly);
    list.clearLeftList();
    list.clearRightList();
    list.clearList();
    QVERIFY(!TrainKeys::moveLeftItemToRightByKey(
        &list, core::trainLabel(QStringLiteral("G1"), kFrom, kTo)));
    QVERIFY(!TrainKeys::moveRightItemToLeftByKey(
        &list, core::trainLabel(QStringLiteral("G3"), kFrom, kTo)));

    QCOMPARE(list.leftListCount(), size_t(2));
    QCOMPARE(list.rightListCount(), size_t(1));
    QCOMPARE(countSpy.count(), 0);
    QCOMPARE(orderSpy.count(), 0);

    // 纯渲染 setContent 不受冻结影响（冻结期仍要能刷新显示）。
    TrainKeys::setContent(&list, contentOf({QStringLiteral("A1")}),
                          contentOf({QStringLiteral("A2"), QStringLiteral("A3")}));
    QCOMPARE(list.leftListCount(), size_t(1));
    QCOMPARE(list.rightListCount(), size_t(2));

    // 解冻后搬移恢复。
    list.setEnableEdit();
    list.setLeftCurrentRow(0);
    list.moveCurrentLeftItemToRight();
    QCOMPARE(list.leftListCount(), size_t(0));
    QCOMPARE(list.rightListCount(), size_t(3));
}

void TstWidgets::grabSettingsPageNormalizesLegacyDateAndEnabledStates()
{
    ConfigData config;
    core::ConfigService service;
    service.setValue(core::kGrabSettingGrabTicketDate, QStringLiteral("0"));
    service.setValue(core::kGrabSettingGrabTicketTime, QStringLiteral("09:30:00"));
    service.setValue(core::kGrabSettingGrabFixedTime, false);
    service.setValue(core::kGrabSettingAutoFrozenTrain, false);
    service.setValue(core::kGrabSettingAcceptNewTrain, true);

    QTabWidget tabs;
    app::GrabSettingsPage page(service, &config);
    page.build(&tabs);

    // SettingsPage 是 QObject，控件挂在传入的 QTabWidget 页签里。
    auto *dateCombo = tabs.findChild<QComboBox *>(QStringLiteral("grabTicketDateCombo"));
    auto *timeEdit = tabs.findChild<QTimeEdit *>(QStringLiteral("grabTicketTimeEdit"));
    QVERIFY(dateCombo != nullptr);
    QVERIFY(timeEdit != nullptr);
    const QString expectedDate = QDate::currentDate().addDays(1).toString(
        QStringLiteral("yyyy-MM-dd"));
    QCOMPARE(dateCombo->currentData().toString(), expectedDate);
    QCOMPARE(service.value(core::kGrabSettingGrabTicketDate).toString(), expectedDate);
    QCOMPARE(service.value(core::kGrabSettingGrabTicketTime).toString(),
             QStringLiteral("09:30:00"));
    QCOMPARE(timeEdit->displayFormat(), QStringLiteral("HH:mm:ss"));
    QVERIFY(!dateCombo->isEnabled());
    QVERIFY(!timeEdit->isEnabled());
    // 自动冻结秒数框由 autoFrozenTrain 决定，不随 fixedTimeGrab 误启。
    const QList<QSpinBox *> spins = tabs.findChildren<QSpinBox *>();
    bool frozenChecked = false;
    bool acceptNewTrainChecked = false;
    for (QCheckBox *cb : tabs.findChildren<QCheckBox *>()) {
        if (cb->text() == QStringLiteral("自动冻结")) {
            frozenChecked = cb->isChecked();
        } else if (cb->objectName() == QStringLiteral("grabAcceptNewTrainCb")
                   || cb->text() == QStringLiteral("接受增开列车")) {
            acceptNewTrainChecked = cb->isChecked();
        }
    }
    QVERIFY(!frozenChecked);
    QVERIFY(acceptNewTrainChecked);
    QCOMPARE(spins.size(), 4);
    QVERIFY(!spins[0]->isEnabled());    // 自动冻结秒数
    QVERIFY(!spins[1]->isEnabled());    // 自定义刷票秒数
    QVERIFY(spins[2]->isEnabled());     // 增开列车起始小时
    QVERIFY(spins[3]->isEnabled());     // 增开列车结束小时

    for (QCheckBox *cb : tabs.findChildren<QCheckBox *>()) {
        if (cb->text() == QStringLiteral("定时抢票")) {
            cb->setChecked(true);
        } else if (cb->text() == QStringLiteral("自动冻结")) {
            cb->setChecked(true);
        }
    }
    QVERIFY(dateCombo->isEnabled());
    QVERIFY(timeEdit->isEnabled());
    QVERIFY(spins[0]->isEnabled());
}

void TstWidgets::seatTypeOrderChangeWritesModelAndConfig()
{
    ConfigData config;
    core::ConfigService service;
    service.setValue(core::kSeatTypeSelectedSeatType,
                     QStringList{QStringLiteral("二等座"), QStringLiteral("一等座")});
    SelectionModel model;
    QTabWidget tabs;
    SeatTypeDialog dialog(&model, &config, service);
    dialog.setUp();
    const QStringList initialOrder{QStringLiteral("二等座"), QStringLiteral("一等座")};
    const QStringList reordered{QStringLiteral("一等座"), QStringLiteral("二等座")};
    QCOMPARE(model.seatTypes(), initialOrder);

    dialog.dListWidget->setRightCurrentRow(1);
    dialog.dListWidget->moveRightItemUp();
    QCOMPARE(model.seatTypes(), reordered);
    QCOMPARE(service.value(core::kSeatTypeSelectedSeatType).toStringList(), reordered);
}

void TstWidgets::trainNoDialogRestoresTimeWindowWithoutReset()
{
    ConfigData config;
    core::ConfigService service;
    core::TimeWindow saved;
    saved.beginHour = 22;
    saved.beginMinute = 30;
    saved.endHour = 23;
    saved.endMinute = 45;
    service.setTrainTimeWindow(saved);
    // 显式固定规则选择，避免测试 QSettings 里的历史值影响启用态断言。
    service.setValue(core::kTrainSufficientTicket, true);
    service.setValue(core::kTrainPreferTimeRange, false);

    SelectionModel model;
    TrainNoDialog dialog(&model, &config, service);
    dialog.setUp();
    QCOMPARE(service.trainTimeWindow().beginHour, 22);
    QCOMPARE(service.trainTimeWindow().beginMinute, 30);
    QCOMPARE(service.trainTimeWindow().endHour, 23);
    QCOMPARE(service.trainTimeWindow().endMinute, 45);

    const QList<QTimeEdit *> edits = dialog.findChildren<QTimeEdit *>();
    QCOMPARE(edits.size(), 2);
    QCOMPARE(edits[0]->time(), QTime(22, 30));
    QCOMPARE(edits[1]->time(), QTime(23, 45));
    QVERIFY(!edits[0]->isEnabled());
    QVERIFY(!edits[1]->isEnabled());

    for (QRadioButton *rb : dialog.findChildren<QRadioButton *>()) {
        if (rb->text() == QStringLiteral("以下时间段优先提交")) {
            rb->setChecked(true);
            break;
        }
    }
    QVERIFY(edits[0]->isEnabled());
    QVERIFY(edits[1]->isEnabled());
    QCOMPARE(service.trainTimeWindow().beginHour, 22);
    QCOMPARE(service.trainTimeWindow().endMinute, 45);
}

void TstWidgets::grabPollingClearedWhenGrabStops()
{
    QueryPanelFixture f;
    QPushButton *queryPb = f.panel.widget()->findChild<QPushButton *>(
        QStringLiteral("queryButton"));
    QVERIFY(queryPb != nullptr);
    QCOMPARE(queryPb->text(), QStringLiteral("查询"));
    QVERIFY(queryPb->isEnabled());

    // 抢票启动：流程忙但首轮尚未发出，按钮禁用、文案仍是“查询”。
    f.panel.setFlowBusy(true);
    QVERIFY(!queryPb->isEnabled());

    // 首轮轮询发出：文案切为“抢票轮询中”，禁用且提示“无需手动停止”。
    f.panel.setQueryBusy(true);
    f.panel.setGrabPolling(true);
    QCOMPARE(queryPb->text(), QStringLiteral("抢票轮询中"));
    QCOMPARE(queryPb->toolTip(), QStringLiteral("抢票自动轮询，无需手动停止"));
    QVERIFY(!queryPb->isEnabled());

    // 单轮结算后仍在抢票流程中：轮间隙必须保留轮询态，
    // 不允许在 setQueryBusy(false) 里无条件清 m_grabPolling。
    f.panel.setQueryBusy(false);
    QCOMPARE(queryPb->text(), QStringLiteral("抢票轮询中"));
    QVERIFY(!queryPb->isEnabled());

    // 停止抢票：按钮必须恢复“查询”且可点。
    f.panel.setFlowBusy(false);
    QCOMPARE(queryPb->text(), QStringLiteral("查询"));
    QCOMPARE(queryPb->toolTip(), QStringLiteral("按当前条件查询余票（F5）"));
    QVERIFY(queryPb->isEnabled());

    // 另一条真实时序：stopRound 的 roundStopped 先结算末轮查询，
    // grabStateChanged(false) 随后到达；MainWindow 显式 setGrabPolling(false)。
    f.panel.setFlowBusy(true);
    f.panel.setQueryBusy(true);
    f.panel.setGrabPolling(true);
    f.panel.setQueryBusy(false);
    f.panel.setGrabPolling(false);
    f.panel.setFlowBusy(false);
    QCOMPARE(queryPb->text(), QStringLiteral("查询"));
    QVERIFY(queryPb->isEnabled());
}

void TstWidgets::smsBackDuringCountdownRestoresButtonOnReentry()
{
    ConfigData config;
    core::ConfigService service;
    FakeLoginServiceForWidgetsTest login;
    net::NetworkExecutor executor;
    LoginDialog dialog(&executor, &login, &config, service);
    dialog.setUp();
    dialog.wireServiceEvents();

    // 进入短信验证阶段：按钮初始为“获取验证码”，未填证件号后 4 位时禁用。
    dialog.applyLoginStage(core::LoginStage::SmsVerification);
    QVERIFY(!dialog.smsPb->isHidden());
    QCOMPARE(dialog.smsPb->text(), QStringLiteral("获取验证码"));
    QVERIFY(!dialog.smsPb->isEnabled());

    dialog.idCardNumLe->setText(QStringLiteral("1234"));
    QVERIFY(dialog.smsPb->isEnabled());

    // 点击获取验证码，收到状态机接受事实后才启动倒计时（ 接线）。
    dialog.smsRefreshLimit();
    emit login.smsRequestAccepted();
    emit login.smsSendFinished(true, QString());
    QCoreApplication::processEvents();
    QCOMPARE(dialog.smsPb->text(), tr("%1 秒后重试").arg(60));
    QVERIFY(!dialog.smsPb->isEnabled());
    QVERIFY(dialog.smsCountdownTimer != nullptr);

    // 模拟倒计时走到 47 秒、且界面有一条错误提示时点“返回密码登录”。
    dialog.smsCountdown = 47;
    dialog.smsPb->setText(QStringLiteral("47"));
    dialog.remindLabel2->setText(QStringLiteral("旧提示"));
    dialog.smsBackPb->click();
    QVERIFY(dialog.smsCountdownTimer == nullptr);
    QCOMPARE(dialog.smsPb->text(), QStringLiteral("获取验证码"));
    QVERIFY(dialog.remindLabel2->text().isEmpty());
    QVERIFY(dialog.smsPb->isHidden());

    // 改用密码登录后再次进入短信阶段：按钮不得停在旧数字，且证件号已就绪时应可点。
    dialog.applyLoginStage(core::LoginStage::UserNamePassword);
    dialog.applyLoginStage(core::LoginStage::SmsVerification);
    QVERIFY(!dialog.smsPb->isHidden());
    QCOMPARE(dialog.smsPb->text(), QStringLiteral("获取验证码"));
    QVERIFY(dialog.smsPb->isEnabled());
    QVERIFY(dialog.smsCountdownTimer == nullptr);
}

void TstWidgets::smsResetClearsCountdownAndStaleFields()
{
    ConfigData config;
    core::ConfigService service;
    FakeLoginServiceForWidgetsTest login;
    net::NetworkExecutor executor;
    LoginDialog dialog(&executor, &login, &config, service);
    dialog.setUp();
    dialog.wireServiceEvents();

    dialog.applyLoginStage(core::LoginStage::SmsVerification);
    dialog.idCardNumLe->setText(QStringLiteral("4321"));
    dialog.smsLe->setText(QStringLiteral("123456"));
    dialog.smsRefreshLimit();
    emit login.smsRequestAccepted();
    emit login.smsSendFinished(true, QString());
    QCoreApplication::processEvents();
    QVERIFY(dialog.smsCountdownTimer != nullptr);

    dialog.reset();
    QVERIFY(dialog.smsCountdownTimer == nullptr);
    QCOMPARE(dialog.smsPb->text(), QStringLiteral("获取验证码"));
    QVERIFY(!dialog.smsPb->isEnabled());
    QVERIFY(dialog.idCardNumLe->text().isEmpty());
    QVERIFY(dialog.smsLe->text().isEmpty());
    QVERIFY(dialog.remindLabel2->text().isEmpty());
}

void TstWidgets::autoRefreshSkipsStationEditingAndKeepsCommittedCondition()
{
    QueryPanelFixture f;
    f.directory.codeByName.insert(QStringLiteral("北京"), QStringLiteral("VAP"));
    f.directory.codeByName.insert(QStringLiteral("上海"), QStringLiteral("SHH"));
    f.directory.entries.append({QByteArrayLiteral("北京"), QByteArrayLiteral("VAP"),
                                QByteArrayLiteral("beijing"), QByteArrayLiteral("bj")});
    f.directory.entries.append({QByteArrayLiteral("上海"), QByteArrayLiteral("SHH"),
                                QByteArrayLiteral("shanghai"), QByteArrayLiteral("sh")});
    f.config.userConfig.staFromName = QStringLiteral("北京");
    f.config.userConfig.staToName = QStringLiteral("上海");
    f.config.setStationCodes(QStringLiteral("VAP"), QStringLiteral("SHH"));
    f.panel.restoreFromConfig();

    QLineEdit *fromEdit = f.panel.widget()->findChild<QLineEdit *>();
    QVERIFY(fromEdit != nullptr);
    QCOMPARE(f.config.getUserConfig().staFromCode, QStringLiteral("VAP"));
    QVERIFY(!f.panel.isEditingStation());

    // 用户正在改站名但未选补全（草稿无效、焦点还在输入框）：自动刷新跳过本拍。
    f.panel.widget()->show();
    fromEdit->setFocus();
    fromEdit->setText(QStringLiteral("无效草稿"));
    QCoreApplication::processEvents();
    QVERIFY(f.panel.isEditingStation());
    QVERIFY(f.panel.prepareQueryCondition(false));
    QCOMPARE(f.config.getUserConfig().staFromCode, QStringLiteral("VAP"));
    QCOMPARE(f.config.getUserConfig().staFromName, QStringLiteral("北京"));
    QCOMPARE(fromEdit->text(), QStringLiteral("无效草稿"));

    fromEdit->clearFocus();
    QVERIFY(!f.panel.isEditingStation());
    QCOMPARE(fromEdit->text(), QStringLiteral("无效草稿"));
    // 手动查询仍会提交草稿并检测到无效站名（不因自动刷新语义而放过）。
    QVERIFY(!f.panel.prepareQueryCondition(true));
}

void TstWidgets::saleTimeQueryGenerationGuardsLateReplies()
{
    ConfigData config;
    FakeSaleTimeServiceForWidgetsTest query;
    net::NetworkExecutor executor;
    SellTimeQueryDialog dialog(&executor, &query, &config);
    dialog.setStationCodeResolver([](const QString &) { return QStringLiteral("VAP"); });
    dialog.setQueryText(QStringLiteral("北京"));
    dialog.wireServiceEvents();
    QPushButton *queryPb = dialog.findChild<QPushButton *>();
    QVERIFY(queryPb != nullptr);

    // 12 秒内再次点击查询：代次自增，旧代超时/回包不得结算新一轮。
    queryPb->click();
    QCOMPARE(query.lastScNameGeneration, quint64(1));
    queryPb->click();
    QCOMPARE(query.lastScNameGeneration, quint64(2));
    QCOMPARE(queryPb->text(), QStringLiteral("查询中…"));
    QVERIFY(queryPb->isEnabled());

    // 查询在途时用户改了输入框，但本轮冻结的是发请求时的站码快照。
    dialog.setQueryText(QStringLiteral("上海"));

    core::SaleTimeStations stations;
    stations.codeToName.insert(QStringLiteral("VAP"), QStringLiteral("北京"));
    emit query.saleTimeStationsReceived(1, stations);
    QCoreApplication::processEvents();
    QCOMPARE(queryPb->text(), QStringLiteral("查询中…"));
    QCOMPARE(query.lastCatalogGeneration, quint64(0));

    // 旧代失败也不能改写新轮按钮。
    emit query.saleTimeQueryFailed(1, QStringLiteral("旧轮失败"));
    QCoreApplication::processEvents();
    QCOMPARE(queryPb->text(), QStringLiteral("查询中…"));

    emit query.saleTimeStationsReceived(2, stations);
    QCoreApplication::processEvents();
    QCOMPARE(query.lastCatalogGeneration, quint64(2));

    core::SaleTimeCatalog catalog;
    catalog.ok = true;
    catalog.saleTimeByStationCode.insert(QStringLiteral("VAP"), QStringLiteral("1430"));
    emit query.saleTimeCatalogReceived(2, catalog);
    QCoreApplication::processEvents();
    QCOMPARE(query.lastLcTimeGeneration, quint64(2));
    QCOMPARE(query.lastLcTimeCode, QStringLiteral("VAP"));

    emit query.relayTimeListReceived(2, core::RelayTimeList{});
    QCoreApplication::processEvents();
    QVERIFY(queryPb->isEnabled());
    QCOMPARE(queryPb->text(), QStringLiteral("查询"));
}

void TstWidgets::qrPanelFourStatesAndBusyTabSwitch()
{
    ConfigData config;
    core::ConfigService service;
    FakeLoginServiceForWidgetsTest login;
    net::NetworkExecutor executor;
    LoginDialog dialog(&executor, &login, &config, service);
    dialog.setUp();
    dialog.wireServiceEvents();
    dialog.selectQrCodeTab();
    QCOMPARE(dialog.tabWidget->currentIndex(), 1);
    QVERIFY(dialog.qrRefreshPb != nullptr);

    // 加载态：有“加载中…”文案，刷新入口隐藏。
    dialog.setQrCodeLoading(true);
    QCOMPARE(dialog.tipsLabel->text(), QStringLiteral("加载中…"));
    QVERIFY(dialog.qrRefreshPb->isHidden());
    dialog.setQrCodeLoading(false);
    QVERIFY(!dialog.qrRefreshPb->isHidden());

    // 忙碌中切换页签被弹回，不误清忙碌态。
    dialog.setLoginBusy(true);
    dialog.selectPasswordTab();
    QCOMPARE(dialog.tabWidget->currentIndex(), 1);
    QVERIFY(dialog.tipsLabel->text().contains(QStringLiteral("登录请求处理中")));
    dialog.setLoginBusy(false);

    // 已扫待确认态。
    emit login.qrCodeStatusChanged(1);
    QCoreApplication::processEvents();
    QVERIFY(dialog.tipsLabel->text().contains(QStringLiteral("已扫码")));
    QVERIFY(dialog.qrRefreshPb->isHidden());

    // 失效态：给出链接文案与刷新按钮。
    emit login.qrCodeStatusChanged(3);
    QCoreApplication::processEvents();
    QVERIFY(dialog.tipsLabel->text().contains(QStringLiteral("二维码已失效")));
    QVERIFY(!dialog.qrRefreshPb->isHidden());

    // 状态机取消终态：可见闭环，可重试。
    emit login.loginFlowStateChanged(core::loginflow::LoginCancelled);
    QCoreApplication::processEvents();
    QVERIFY(dialog.tipsLabel->text().contains(QStringLiteral("已取消")));
    QVERIFY(!dialog.qrRefreshPb->isHidden());
}

void TstWidgets::validationSubmitFocusesFieldWithoutStealingOnEdit()
{
    QueryPanelFixture f;
    f.panel.widget()->show();
    f.panel.widget()->activateWindow();
    QCoreApplication::processEvents();

    f.config.userConfig.staFromName.clear();
    f.config.userConfig.staFromCode.clear();
    QLineEdit *fromEdit = f.panel.widget()->findChild<QLineEdit *>(QStringLiteral("fromStationEdit"));
    QLineEdit *toEdit = f.panel.widget()->findChild<QLineEdit *>(QStringLiteral("toStationEdit"));
    QPushButton *queryPb = f.panel.widget()->findChild<QPushButton *>(QStringLiteral("queryButton"));
    QLabel *errLabel = f.panel.widget()->findChild<QLabel *>(QStringLiteral("fieldError"));
    QVERIFY(fromEdit != nullptr && toEdit != nullptr && queryPb != nullptr && errLabel != nullptr);
    fromEdit->clear();

    QSignalSpy toastSpy(&f.panel, &app::QueryPanel::validationToastRequested);
    QVERIFY(!f.panel.prepareQueryCondition(true));
    QTRY_VERIFY(QApplication::focusWidget() == fromEdit || fromEdit->hasFocus());
    QVERIFY(errLabel->isVisible());
    QVERIFY(!errLabel->text().isEmpty());
    QCOMPARE(errLabel->buddy(), fromEdit);
    QCOMPARE(toastSpy.count(), 1);

    // 被动编辑完成标红（focusField=false）不得把焦点拽回输入框，也不再刷 Toast。
    queryPb->setFocus(Qt::TabFocusReason);
    QCoreApplication::processEvents();
    f.panel.showValidationError(QStringLiteral("未找到到达站"), toEdit, false);
    QVERIFY(QApplication::focusWidget() != toEdit);
    QCOMPARE(toastSpy.count(), 1);
    QVERIFY(errLabel->buddy() == toEdit);

    f.panel.widget()->hide();
}

namespace {

QStringList makeWidgetTestRawTrain(const QString &trainCode, const QString &startTime)
{
    QStringList train;
    train.resize(int(ETRAININFOMAX));
    train[ESECRETSTR] = QStringLiteral("secret-") + trainCode;
    train[ETRAINNO] = QStringLiteral("train-no-") + trainCode;
    train[ESTATIONTRAINCODE] = trainCode;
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

} // namespace

void TstWidgets::doubleListArrowButtonsAndKeyboardShortcuts()
{
    DoubleListWidget list;
    list.resize(420, 220);
    const QList<QPushButton *> buttons = list.findChildren<QPushButton *>();
    QCOMPARE(buttons.size(), 6);
    for (QPushButton *b : buttons) {
        QCOMPARE(b->objectName(), QStringLiteral("iconButton"));
        QCOMPARE(b->iconSize(), QSize(20, 20));
        QCOMPARE(b->minimumWidth(), 28);
        QCOMPARE(b->maximumWidth(), 28);
        QCOMPARE(b->minimumHeight(), 28);
        QCOMPARE(b->maximumHeight(), 28);
        QVERIFY(!b->accessibleName().isEmpty());
        QVERIFY(!b->isHidden()); // 初始禁用但仍灰色可见
    }

    QListWidget *leftList = list.findChild<QListWidget *>(QStringLiteral("doubleListLeft"));
    QListWidget *rightList = list.findChild<QListWidget *>(QStringLiteral("doubleListRight"));
    QVERIFY(leftList != nullptr && rightList != nullptr);
    QCoreApplication::processEvents();
    const QList<QLabel *> hints = list.findChildren<QLabel *>(QStringLiteral("listEmptyHint"));
    QCOMPARE(hints.size(), 2);
    int initialVisible = 0;
    for (QLabel *h : hints) {
        if (!h->isHidden()) {
            ++initialVisible;
        }
    }
    QCOMPARE(initialVisible, 2);

    list.addLeftItem(QStringLiteral("条目A"), Qt::MatchExactly);
    list.addLeftItem(QStringLiteral("条目B"), Qt::MatchExactly);
    QCoreApplication::processEvents();
    QVERIFY(!leftList->isHidden());
    QCOMPARE(leftList->count(), 2);
    // 左列非空、右列空：只剩右侧空态占位。
    int visibleCount = 0;
    for (QLabel *h : hints) {
        if (!h->isHidden()) {
            ++visibleCount;
            QCOMPARE(h->parentWidget(), rightList->viewport());
        }
    }
    QCOMPARE(visibleCount, 1);

    // 键盘：左列按 → 移当前行到右列；右列按 Alt+↓ 调序、按 ← 移回左列。
    list.setLeftCurrentRow(0);
    QKeyEvent keyRight(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QCoreApplication::sendEvent(leftList->viewport(), &keyRight);
    QCOMPARE(leftList->count(), 1);
    QCOMPARE(rightList->count(), 1);

    QKeyEvent keyRight2(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    list.setLeftCurrentRow(0);
    QCoreApplication::sendEvent(leftList->viewport(), &keyRight2);
    QCOMPARE(rightList->count(), 2);
    // 两件都移到右侧：左列为空显示左占位，右列非空不显示右占位。
    QCOMPARE(leftList->count(), 0);
    for (QLabel *h : hints) {
        if (h->parentWidget() == leftList->viewport()) {
            QVERIFY(!h->isHidden());
        } else {
            QVERIFY(h->isHidden());
        }
    }

    // 把 currentRow 放到右列第 2 行后用 Alt+Up 上移一位。
    list.setRightCurrentRow(1);
    const QString firstBefore = rightList->item(0)->text();
    const QString secondBefore = rightList->item(1)->text();
    QKeyEvent altUp(QEvent::KeyPress, Qt::Key_Up, Qt::AltModifier);
    QCoreApplication::sendEvent(rightList->viewport(), &altUp);
    QCOMPARE(rightList->item(0)->text(), secondBefore);
    QCOMPARE(rightList->item(1)->text(), firstBefore);

    QKeyEvent keyLeft(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
    QCoreApplication::sendEvent(rightList->viewport(), &keyLeft);
    QCOMPARE(rightList->count(), 1);
    QCOMPARE(leftList->count(), 1);
}

void TstWidgets::elidedLabelTooltipKeepsFullTextWithHint()
{
    ElidedLabel label(QStringLiteral("启用 · 优先候补"));
    label.setHint(QStringLiteral("开关在设置页；“编辑”可调整候补参数"));
    QVERIFY(label.toolTip().contains(QStringLiteral("启用 · 优先候补")));
    QVERIFY(label.toolTip().contains(QStringLiteral("开关在设置页")));

    label.setElidedText(QStringLiteral("启用 · 优先候补 · 强制候补"));
    QVERIFY(label.toolTip().contains(QStringLiteral("启用 · 优先候补 · 强制候补")));
    QVERIFY(label.toolTip().contains(QStringLiteral("开关在设置页")));

    // 空说明时回退为纯完整文本。
    label.setHint(QString());
    QCOMPARE(label.toolTip(), QStringLiteral("启用 · 优先候补 · 强制候补"));
}

void TstWidgets::summaryTooltipRolesAndColorStayInSync()
{
    core::TrainRow row;
    row.trainCode = QStringLiteral("G1");
    row.trainNo = QStringLiteral("NO1");
    row.fromStationName = QStringLiteral("北京");
    row.toStationName = QStringLiteral("上海");
    row.startTime = QStringLiteral("08:00");
    row.arriveTime = QStringLiteral("12:00");
    row.duration = QStringLiteral("04:00");

    core::TrainSeatCell second;
    second.bucket = core::PriceBucket::Second;
    second.text = QStringLiteral("有");
    second.hasText = true;
    second.hasPrice = true;
    second.price = 553.0;

    core::TrainSeatCell first;
    first.bucket = core::PriceBucket::First;
    first.text = QStringLiteral("无");
    first.hasText = true;
    first.hasPrice = true;
    first.price = 933.0;
    row.seats = {second, first};

    core::TrainRowResult result;
    result.rows = {row};
    result.totalCount = 1;
    result.shownCount = 1;

    QStandardItemModel model;
    QTableView view;
    view.setModel(&model);
    app::TrainTableWidget writer(&view);

    QVERIFY(writer.showRows(result, false));
    const QModelIndex sidx = model.index(0, ESEATSUMMARYCOL);
    QVERIFY(sidx.isValid());
    const QString summaryText = sidx.data(Qt::DisplayRole).toString();
    QVERIFY(summaryText.contains(QStringLiteral("二等")));
    // 余票模式 ToolTip 显示当前摘要（不再是票价），且有余票色（绿）而非统一灰。
    QCOMPARE(sidx.data(Qt::ToolTipRole).toString(), summaryText);
    QVERIFY(sidx.data(Qt::ForegroundRole).value<QBrush>().color() != QColor(95, 107, 122));

    // 改“一等”价格（文本仍为“无”，摘要文本不变但 priceSummary 变了）：价格摘要角色必须同步。
    row.seats[1].price = 888.0;
    result.rows = {row};
    QVERIFY(writer.showRows(result, false));
    QCOMPARE(sidx.data(Qt::DisplayRole).toString(), summaryText);
    QCOMPARE(sidx.data(Qt::ToolTipRole).toString(), summaryText);
    QVERIFY(sidx.data(ESEATSUMMARYPRICEROLE).toString().contains(QStringLiteral("888")));

    const QColor availColor = sidx.data(Qt::ForegroundRole).value<QBrush>().color();
    // 全“无”时余票摘要配色与有票不同（不再是统一灰，且随余票状态变化）。
    core::TrainSeatCell none = second;
    none.text = QStringLiteral("无");
    row.seats[0] = none;
    result.rows = {row};
    QVERIFY(writer.showRows(result, false));
    const QColor soldOutColor = sidx.data(Qt::ForegroundRole).value<QBrush>().color();
    QVERIFY(soldOutColor != availColor);
    // 颜色值为对比度加深后的状态色（ 门禁保证对比度，这里核对常量色板）。
    QCOMPARE(soldOutColor, QColor(95, 107, 122));
    QCOMPARE(availColor, QColor(23, 114, 53));

    // 控制器侧：applyShowType 切换时 ToolTip 跟着当前模式更新。
    ConfigData config;
    core::LogBus log;
    app::TrainTableController controller(nullptr, &config, &log, nullptr);
    controller.setShowPriceProvider([]() { return false; });
    row.seats[0] = second;
    result.rows = {row};
    controller.showRows(result);
    QAbstractItemModel *cmodel = controller.view()->model();
    const QModelIndex cidx = cmodel->index(0, ESEATSUMMARYCOL);
    controller.applyShowType(true);
    const QString priceShown = cidx.data(Qt::DisplayRole).toString();
    QVERIFY(priceShown.contains(QStringLiteral("888")));
    QCOMPARE(cidx.data(Qt::ToolTipRole).toString(), priceShown);
    controller.applyShowType(false);
    const QString availShown = cidx.data(Qt::DisplayRole).toString();
    QCOMPARE(availShown, summaryText);
    QCOMPARE(cidx.data(Qt::ToolTipRole).toString(), availShown);
}



//  回归：未变化行不得进入 freeRows 被变化行覆盖。
// 场景：模型行序被表头排序打乱后，旧 G1（键变化）写到未变化 G2 的行上，G2 丢失。
void TstWidgets::trainTableRowReuseKeepsUnchangedRows()
{
    auto makeRow = [](const QString &code, const QString &start) {
        core::TrainRow row;
        row.trainCode = code;
        row.trainNo = QStringLiteral("NO-") + code;
        row.fromStationName = QStringLiteral("北京南");
        row.toStationName = QStringLiteral("上海虹桥");
        row.startTime = start;
        row.arriveTime = QStringLiteral("12:00");
        row.duration = QStringLiteral("04:00");
        core::TrainSeatCell seat;
        seat.bucket = core::PriceBucket::Second;
        seat.text = QStringLiteral("有");
        seat.hasText = true;
        seat.hasPrice = true;
        seat.price = 100.0;
        row.seats = {seat};
        return row;
    };
    core::TrainRowResult first;
    first.rows = {makeRow(QStringLiteral("G1"), QStringLiteral("08:00")),
                  makeRow(QStringLiteral("G2"), QStringLiteral("09:00"))};
    first.totalCount = 2;
    first.shownCount = 2;

    QStandardItemModel model;
    QTableView view;
    view.setModel(&model);
    app::TrainTableWidget writer(&view);
    QVERIFY(writer.showRows(first, false));

    // 模拟用户点表头按发车时间降序：模型里 G2 排到第 0 行，G1 在第 1 行。
    model.sort(ESTARTTIMECOL, Qt::DescendingOrder);
    QCOMPARE(model.index(0, ETRAINNOCOL).data(Qt::DisplayRole).toString(), QStringLiteral("G2"));

    // 新数据：G2 完全未变；G1 发车时间变了（稳定键变化），必须仍占用一个空闲行。
    core::TrainRowResult second;
    second.rows = {makeRow(QStringLiteral("G2"), QStringLiteral("09:00")),
                   makeRow(QStringLiteral("G1"), QStringLiteral("10:00"))};
    second.totalCount = 2;
    second.shownCount = 2;
    QVERIFY(writer.showRows(second, false));

    QStringList codes;
    for (int row = 0; row < model.rowCount(); ++row) {
        codes.append(model.index(row, ETRAINNOCOL).data(Qt::DisplayRole).toString());
    }
    codes.sort();
    QCOMPARE(codes, (QStringList{QStringLiteral("G1"), QStringLiteral("G2")}));
    // 未变化的 G2 行内容完好，G1 新时间已写入。
    for (int row = 0; row < model.rowCount(); ++row) {
        const QString code = model.index(row, ETRAINNOCOL).data(Qt::DisplayRole).toString();
        if (code == QStringLiteral("G1")) {
            QCOMPARE(model.index(row, ESTARTTIMECOL).data(Qt::DisplayRole).toString(),
                     QStringLiteral("10:00"));
        } else if (code == QStringLiteral("G2")) {
            QCOMPARE(model.index(row, ESTARTTIMECOL).data(Qt::DisplayRole).toString(),
                     QStringLiteral("09:00"));
        }
    }
}void TstWidgets::filterAllHiddenShowsAdjustPlaceholder()
{
    ConfigData config;
    config.generalSetting.startTimeRange1 = 20;
    config.generalSetting.startTimeRange2 = 22;
    config.generalSetting.filterSameCityStation = false;
    config.userConfig.staFromName = QStringLiteral("北京");
    config.userConfig.staToName = QStringLiteral("上海");
    core::LogBus log;
    app::TrainTableController controller(nullptr, &config, &log, nullptr);
    controller.setShowPriceProvider([]() { return false; });

    QTableView *view = controller.view();
    view->resize(800, 400);
    QLabel *emptyLabel = view->viewport()->findChild<QLabel *>(QStringLiteral("tableEmptyState"));
    QVERIFY(emptyLabel != nullptr);

    core::TicketQueryResult qr;
    qr.stationMap.insert(QStringLiteral("BJP"), QStringLiteral("北京"));
    qr.stationMap.insert(QStringLiteral("SHH"), QStringLiteral("上海"));
    qr.trains.append(makeWidgetTestRawTrain(QStringLiteral("G123"), QStringLiteral("08:00")));

    // 1. 服务端有 1 趟车但全部被时段筛选隐藏 → 筛选空态 + 可键盘/鼠标点“调整筛选”。
    const app::TrainTablePresentInfo info = controller.present(qr);
    QCOMPARE(info.total, 1);
    QCOMPARE(info.shown, 0);
    QVERIFY(info.filtered);
    QVERIFY(!emptyLabel->isHidden());
    QVERIFY(emptyLabel->text().contains(QStringLiteral("当前筛选条件下无车次")));
    QVERIFY(emptyLabel->text().contains(QStringLiteral("href=\"adjustFilter\"")));
    QVERIFY((emptyLabel->textInteractionFlags() & Qt::LinksAccessibleByKeyboard) != 0);
    QVERIFY(!emptyLabel->property("error").toBool());

    QSignalSpy filterSpy(&controller, &app::TrainTableController::filterAdjustRequested);
    emit emptyLabel->linkActivated(QStringLiteral("adjustFilter"));
    QCOMPARE(filterSpy.count(), 1);

    // 2. 放宽时段后同一批车次正常展示 → 空态收起。
    config.generalSetting.startTimeRange1 = 0;
    config.generalSetting.startTimeRange2 = 24;
    const app::TrainTablePresentInfo shownInfo = controller.present(qr);
    QCOMPARE(shownInfo.shown, 1);
    QVERIFY(emptyLabel->isHidden());

    // 3. 服务端本身零车次 → “该区间暂无车次”普通文本占位。
    qr.trains.clear();
    const app::TrainTablePresentInfo emptyInfo = controller.present(qr);
    QCOMPARE(emptyInfo.total, 0);
    QVERIFY(!emptyLabel->isHidden());
    QVERIFY(emptyLabel->text().contains(QStringLiteral("该区间暂无车次")));
    QVERIFY(!emptyLabel->text().contains(QStringLiteral("href=")));

    // 4. 查询失败走错误态（红字 error 属性）。
    controller.setQueryError(QStringLiteral("查询超时，请按 F5 重试"));
    QVERIFY(!emptyLabel->isHidden());
    QVERIFY(emptyLabel->property("error").toBool());
    QCOMPARE(emptyLabel->text(), QStringLiteral("查询超时，请按 F5 重试"));
}

void TstWidgets::lineChartEmbeddedEscDoesNotHideAndSinglePointVisible()
{
    QWidget host;
    QVBoxLayout *layout = new QVBoxLayout(&host);
    LineChartView chart(&host);
    chart.setWindowFlags(Qt::Widget); // 与 LogDock 内嵌一致：去掉 QDialog 默认的 Qt::Window 标志
    layout->addWidget(&chart);
    host.show();
    chart.show();
    QCoreApplication::processEvents();
    QVERIFY(chart.isVisible());
    QVERIFY(!chart.isWindow());

    // 内嵌态：Esc 与 reject() 都不能把嵌在日志区里的图表藏起来。
    QTest::keyClick(&chart, Qt::Key_Escape);
    QCoreApplication::processEvents();
    QVERIFY(chart.isVisible());
    QVERIFY(host.isVisible());
    chart.reject();
    QVERIFY(chart.isVisible());

    // 单采样点：必须开启 pointsVisible + markerSize，横轴刻度锚定 0、间隔 2。
    chart.update(42);
    QChartView *cv = chart.findChild<QChartView *>();
    QVERIFY(cv != nullptr && cv->chart() != nullptr);
    QLineSeries *ls = qobject_cast<QLineSeries *>(cv->chart()->series().value(0));
    QVERIFY(ls != nullptr);
    QVERIFY(ls->pointsVisible());
    QCOMPARE(ls->markerSize(), qreal(3));
    QCOMPARE(ls->points().size(), 1);
    QValueAxis *ax = qobject_cast<QValueAxis *>(cv->chart()->axes(Qt::Horizontal).value(0));
    QVERIFY(ax != nullptr);
    QVERIFY(!ax->isReverse());
    QCOMPARE(ax->tickAnchor(), 0.0);
    QCOMPARE(ax->tickInterval(), 2.0);

    // 独立窗口态：Esc/reject 仍可正常关闭窗口。
    LineChartView topLevel;
    topLevel.show();
    QVERIFY(topLevel.isWindow());
    topLevel.reject();
    QVERIFY(!topLevel.isVisible());
}

void TstWidgets::frozenTrainDialogRendersUnfreezesAndPreservesSelection()
{
    net::NetworkExecutor executor;
    FakeFrozenTrainServiceForWidgetsTest query;
    FrozenTrainDialog dialog(&executor, &query);

    auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("frozenTrainTable"));
    auto *status = dialog.findChild<QLabel *>(QStringLiteral("frozenTrainStatusLabel"));
    auto *unfreezeBtn = dialog.findChild<QPushButton *>(QStringLiteral("unfreezeSelectedButton"));
    auto *clearBtn = dialog.findChild<QPushButton *>(QStringLiteral("unfreezeAllButton"));
    QVERIFY(table != nullptr && status != nullptr && unfreezeBtn != nullptr && clearBtn != nullptr);
    QCOMPARE(table->rowCount(), 0);
    QVERIFY(!unfreezeBtn->isEnabled());
    QVERIFY(!clearBtn->isEnabled());

    const core::TrainIdentifyKey g1(QStringLiteral("G1"),
                                    QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g2(QStringLiteral("D2"),
                                    QStringLiteral("北京南"), QStringLiteral("天津"));
    emit query.frozenTrainsUpdated({{g1, 30}, {g2, 12}});
    QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 2, 1000);

    // 找到  所在行并选中，再推一次倒计时快照，选中态应保留且秒数更新。
    int d2Row = -1;
    for (int r = 0; r < table->rowCount(); ++r) {
        if (table->item(r, 0)->text() == QStringLiteral("D2")) {
            d2Row = r;
        }
    }
    QVERIFY(d2Row >= 0);
    table->selectRow(d2Row);
    QVERIFY(unfreezeBtn->isEnabled());
    QVERIFY(clearBtn->isEnabled());

    emit query.frozenTrainsUpdated({{g1, 29}, {g2, 11}});
    QTRY_VERIFY_WITH_TIMEOUT(table->item(0, 3)->text() == QStringLiteral("29 秒")
                                 || table->item(1, 3)->text() == QStringLiteral("29 秒"), 1000);
    unfreezeBtn->click();
    QCOMPARE(query.removedFrozenKeys, QList<core::TrainIdentifyKey>{g2});

    // 模拟网络侧移除后的推送： 消失，无选中时禁用解除选中。
    emit query.frozenTrainsUpdated({{g1, 28}});
    QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 1, 1000);
    QVERIFY(!unfreezeBtn->isEnabled());
    QVERIFY(clearBtn->isEnabled());

    clearBtn->click();
    QCOMPARE(query.clearFrozenCalls, 1);

    emit query.frozenTrainsUpdated({});
    QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 0, 1000);
    QCOMPARE(status->text(), QStringLiteral("当前没有冻结车次"));
    QVERIFY(!clearBtn->isEnabled());

    // 打开窗口时主动拉取一次快照（refresh 经 executor 投递到 query）。
    const int beforeShowRequests = query.frozenSnapshotRequests;
    dialog.show();
    QCoreApplication::processEvents();
    QVERIFY(query.frozenSnapshotRequests > beforeShowRequests);
    dialog.close();
}

void TstWidgets::completerPopupEnterEscTabBehave()
{
    QueryPanelFixture f;
    f.directory.entries.append(StationEntry{
        QStringLiteral("北京").toUtf8(), QByteArray("VAP"), QByteArray("beijing"), QByteArray("bj")});
    f.directory.entries.append(StationEntry{
        QStringLiteral("白集").toUtf8(), QByteArray("BJI"), QByteArray("baiji"), QByteArray("bj")});
    f.directory.codeByName.insert(QStringLiteral("北京"), QStringLiteral("VAP"));
    f.directory.codeByName.insert(QStringLiteral("白集"), QStringLiteral("BJI"));
    f.panel.installCompleters(f.directory);
    f.panel.widget()->show();
    CompleteEdit *fromEdit =
        f.panel.widget()->findChild<CompleteEdit *>(QStringLiteral("fromStationEdit"));
    QVERIFY(fromEdit != nullptr);
    fromEdit->setFocus();
    QCoreApplication::processEvents();

    QTest::keyClicks(fromEdit, QStringLiteral("bj"));
    QCoreApplication::processEvents();
    InputCompleter *ic = fromEdit->completer();
    QVERIFY(ic != nullptr && ic->popup() != nullptr && ic->popup()->isVisible());
    QVERIFY(ic->popup()->currentIndex().isValid());
    QCOMPARE(ic->popup()->currentIndex().row(), 0);
    QVERIFY(ic->popup()->selectionModel()->hasSelection());

    const QString firstDisplay =
        ic->completionModel()->data(ic->completionModel()->index(0, 0), Qt::DisplayRole).toString();
    const QString expectedName = firstDisplay.section(QLatin1Char(' '), 0, 0);
    QVERIFY(!expectedName.isEmpty());

    // Enter：直接提交第 0 行（无需先按 Down），关弹层并落模型。
    QSignalSpy returnSpy(fromEdit, &QLineEdit::returnPressed);
    QTest::keyClick(fromEdit, Qt::Key_Return);
    QCoreApplication::processEvents();
    QVERIFY(!ic->popup()->isVisible());
    QCOMPARE(fromEdit->text(), expectedName);
    QCOMPARE(returnSpy.count(), 1);
    QCOMPARE(AppConfig::instance().data().getUserConfig().staFromName, expectedName);

    // Esc：只收起弹层、保留已输入文本。
    fromEdit->setFocus();
    fromEdit->selectAll();
    QTest::keyClicks(fromEdit, QStringLiteral("bj"));
    QCoreApplication::processEvents();
    QVERIFY(ic->popup()->isVisible());
    const QString beforeEsc = fromEdit->text();
    QTest::keyClick(fromEdit, Qt::Key_Escape);
    QCoreApplication::processEvents();
    QVERIFY(!ic->popup()->isVisible());
    QCOMPARE(fromEdit->text(), beforeEsc);

    // QDialog（起售查询）里：弹层 Esc 不关对话框；Tab 关弹层并正常移动焦点。
    ConfigData sdConfig;
    FakeSaleTimeServiceForWidgetsTest sdQuery;
    net::NetworkExecutor sdExecutor;
    SellTimeQueryDialog sd(&sdExecutor, &sdQuery, &sdConfig);
    sd.setCompleter(new InputCompleter(StationCompletionIndex::build(f.directory), &sd));
    sd.show();
    CompleteEdit *le = sd.findChild<CompleteEdit *>();
    QVERIFY(le != nullptr && le->completer() != nullptr);
    le->setFocus();
    QCoreApplication::processEvents();
    QTest::keyClicks(le, QStringLiteral("bj"));
    QCoreApplication::processEvents();
    QVERIFY(le->completer()->popup()->isVisible());
    QTest::keyClick(le, Qt::Key_Escape);
    QCoreApplication::processEvents();
    QVERIFY(!le->completer()->popup()->isVisible());
    QVERIFY(sd.isVisible());

    le->selectAll();
    QTest::keyClicks(le, QStringLiteral("bj"));
    QCoreApplication::processEvents();
    QVERIFY(le->completer()->popup()->isVisible());
    QTest::keyClick(le, Qt::Key_Tab);
    QCoreApplication::processEvents();
    QVERIFY(!le->completer()->popup()->isVisible());
    QVERIFY(QApplication::focusWidget() != le);
    sd.hide();
    f.panel.widget()->hide();
}

void TstWidgets::seatVisualSyncAcrossTypeSwitchAndClear()
{
    SeatDialog dialog;
    dialog.show();
    QComboBox *typeCb = nullptr;
    for (QComboBox *cb : dialog.findChildren<QComboBox *>()) {
        if (cb->findText(QStringLiteral("二等座")) >= 0) {
            typeCb = cb;
            break;
        }
    }
    QVERIFY(typeCb != nullptr);
    typeCb->setCurrentIndex(1);
    ClickLabel *slot0 = dialog.findChild<ClickLabel *>(QStringLiteral("seatSlot0"));
    ClickLabel *slot2 = dialog.findChild<ClickLabel *>(QStringLiteral("seatSlot2"));
    QVERIFY(slot0 != nullptr && slot2 != nullptr);

    // 选中二等座 1A（slot0）：属性、图标态、无障碍描述同步为已选。
    QTest::mouseClick(slot0, Qt::LeftButton);
    QCOMPARE(slot0->property("selected").toBool(), true);
    QCOMPARE(slot0->accessibleDescription(), QStringLiteral("已选"));

    // 切到特等座（slot0 隐藏），再切一等座（slot0 显示但未选）：视觉与无障碍必须跟随新席别。
    typeCb->setCurrentIndex(2);
    QCOMPARE(slot0->property("selected").toBool(), false);
    QCOMPARE(slot0->accessibleDescription(), QStringLiteral("未选"));
    typeCb->setCurrentIndex(0);
    QVERIFY(!slot0->isHidden() || slot0->property("selected").toBool() == false);
    typeCb->setCurrentIndex(1);
    QCOMPARE(slot0->property("selected").toBool(), true);

    // 清空当前席别后：模型清空，selected 属性与无障碍描述一并复位。
    QPushButton *clearBtn = nullptr;
    for (QPushButton *pb : dialog.findChildren<QPushButton *>()) {
        if (pb->text() == QStringLiteral("清空当前席别")) {
            clearBtn = pb;
            break;
        }
    }
    QVERIFY(clearBtn != nullptr);
    clearBtn->click();
    QCOMPARE(slot0->property("selected").toBool(), false);
    QCOMPARE(slot0->accessibleDescription(), QStringLiteral("未选"));
    dialog.hide();
}

void TstWidgets::selectionDialogsUseInstantEffectWording()
{
    auto verifySemantics = [](QDialog &d, int expectedDoneButtons) {
        int okTextCount = 0;
        int doneCount = 0;
        for (QPushButton *pb : d.findChildren<QPushButton *>()) {
            if (pb->text() == QStringLiteral("确定")) {
                ++okTextCount;
            }
            if (pb->text() == QStringLiteral("完成")) {
                ++doneCount;
            }
        }
        QCOMPARE(okTextCount, 0);
        QCOMPARE(doneCount, expectedDoneButtons);
        bool foundHint = false;
        for (QLabel *lab : d.findChildren<QLabel *>(QStringLiteral("settingsHint"))) {
            if (lab->text() == QStringLiteral("更改即时生效，关闭即可")) {
                foundHint = true;
            }
        }
        QVERIFY(foundHint);
    };

    SeatDialog seat;
    verifySemantics(seat, 2);

    SelectionModel model;
    ConfigData config;
    core::ConfigService service;
    SeatTypeDialog seatType(&model, &config, service);
    seatType.setUp();
    verifySemantics(seatType, 1);

    PassengerDialog passenger(nullptr, nullptr, &model, &config, service);
    passenger.setUp();
    verifySemantics(passenger, 1);

    TrainNoDialog trainNo(&model, &config, service);
    trainNo.setUp();
    verifySemantics(trainNo, 1);
}

void TstWidgets::grabAcceptNewTrainSeparatedIntoScopeGroup()
{
    ConfigData config;
    core::ConfigService service;
    app::GrabSettingsPage page(service, &config, nullptr);
    QTabWidget tab;
    page.build(&tab);

    QCheckBox *cb = tab.findChild<QCheckBox *>(QStringLiteral("grabAcceptNewTrainCb"));
    QVERIFY(cb != nullptr);
    QCOMPARE(cb->text(), QStringLiteral("接受增开列车（抢票）"));
    QVERIFY(cb->toolTip().contains(QStringLiteral("抢票")));
    QVERIFY(cb->toolTip().contains(QStringLiteral("候补")));

    QGroupBox *group = nullptr;
    for (QWidget *w = cb->parentWidget(); w != nullptr; w = w->parentWidget()) {
        group = qobject_cast<QGroupBox *>(w);
        if (group != nullptr) {
            break;
        }
    }
    QVERIFY(group != nullptr);
    QCOMPARE(group->title(), QStringLiteral("抢票范围"));

    cb->setChecked(true);
    QCOMPARE(service.value(core::kGrabSettingAcceptNewTrain).toBool(), true);
    cb->setChecked(false);
    QCOMPARE(service.value(core::kGrabSettingAcceptNewTrain).toBool(), false);
}

// 定时抢票优化：独立分组、含 1/2 RTT 与 1/4 RTT 两项并带 tooltip 说明，落盘枚举值。
void TstWidgets::fixedTimeOptimizeGroupRadioButtonsAreExclusiveAndHaveTooltips()
{
    ConfigData config;
    core::ConfigService service;
    // QSettings 默认后端跨进程保留：先显式归零，避免上一次运行残留影响初值断言。
    service.setValue(core::kGrabSettingFixedTimeOptimize, int(EGRABTIMEOPTIMIZENONE));
    app::GrabSettingsPage page(service, &config, nullptr);
    QTabWidget tab;
    page.build(&tab);

    QGroupBox *group = tab.findChild<QGroupBox *>(QStringLiteral("grabFixedTimeOptimizeGroup"));
    QVERIFY(group != nullptr);
    QCOMPARE(group->title(), QStringLiteral("定时抢票优化"));
    QVERIFY(group->toolTip().contains(QStringLiteral("RTT")));
    QVERIFY(group->toolTip().contains(QStringLiteral("立即补查")));

    auto findRadio = [&tab](const QString &text) -> QRadioButton * {
        for (QRadioButton *rb : tab.findChildren<QRadioButton *>()) {
            if (rb->text() == text) {
                return rb;
            }
        }
        return nullptr;
    };
    QRadioButton *noneRb = findRadio(QStringLiteral("默认（不提前）"));
    QRadioButton *halfRb = findRadio(QStringLiteral("首次查询提前1/2 RTT"));
    QRadioButton *quarterRb = findRadio(QStringLiteral("首次查询提前1/4 RTT"));
    QVERIFY(noneRb != nullptr);
    QVERIFY(halfRb != nullptr);
    QVERIFY(quarterRb != nullptr);
    QVERIFY(halfRb->toolTip().contains(QStringLiteral("1/2")));
    QVERIFY(halfRb->toolTip().contains(QStringLiteral("立即补查")));
    QVERIFY(quarterRb->toolTip().contains(QStringLiteral("1/4")));
    QVERIFY(quarterRb->toolTip().contains(QStringLiteral("立即补查")));

    QCOMPARE(service.value(core::kGrabSettingFixedTimeOptimize).toInt(), int(EGRABTIMEOPTIMIZENONE));
    QVERIFY(noneRb->isChecked());
    halfRb->setChecked(true);
    QCOMPARE(service.value(core::kGrabSettingFixedTimeOptimize).toInt(), int(EGRABTIMEOPTIMIZEHALFRTT));
    QVERIFY(!noneRb->isChecked());
    QVERIFY(!quarterRb->isChecked());
    quarterRb->setChecked(true);
    QCOMPARE(service.value(core::kGrabSettingFixedTimeOptimize).toInt(), int(EGRABTIMEOPTIMIZEQUARTERRTT));
    QVERIFY(!halfRb->isChecked());

    // 重新构建页面时初值须来自模型。
    config.grabSetting.fixedTimeOptimize = EGRABTIMEOPTIMIZEQUARTERRTT;
    QTabWidget tab2;
    app::GrabSettingsPage page2(service, &config, nullptr);
    page2.build(&tab2);
    QRadioButton *restored = nullptr;
    for (QRadioButton *rb : tab2.findChildren<QRadioButton *>()) {
        if (rb->text() == QStringLiteral("首次查询提前1/4 RTT")) {
            restored = rb;
        }
    }
    QVERIFY(restored != nullptr);
    QVERIFY(restored->isChecked());
    // 复位默认，避免残留到后续测试或下一次运行。
    service.setValue(core::kGrabSettingFixedTimeOptimize, int(EGRABTIMEOPTIMIZENONE));
}

// 静音车厢席位偏好：三组单选按钮必须互斥，且选中哪组就落盘哪个枚举值。
void TstWidgets::silentCarModeRadioButtonsAreExclusiveAndPersist()
{
    ConfigData config;
    core::ConfigService service;
    app::GrabSettingsPage page(service, &config, nullptr);
    QTabWidget tab;
    page.build(&tab);

    // 三个单选按钮按文案定位（按钮组本身是 QButtonGroup，不在控件子树里）。
    auto findRadio = [&tab](const QString &text) -> QRadioButton * {
        for (QRadioButton *rb : tab.findChildren<QRadioButton *>()) {
            if (rb->text() == text) {
                return rb;
            }
        }
        return nullptr;
    };
    QRadioButton *defaultRb = findRadio(QStringLiteral("默认"));
    QRadioButton *preferRb = findRadio(QStringLiteral("分配静音车厢"));
    QRadioButton *avoidRb = findRadio(QStringLiteral("不分配静音车厢"));
    QVERIFY(defaultRb != nullptr);
    QVERIFY(preferRb != nullptr);
    QVERIFY(avoidRb != nullptr);

    // 默认不表态：落盘值为 0。
    QCOMPARE(service.value(core::kGrabSettingSilentCarMode).toInt(), 0);
    QVERIFY(defaultRb->isChecked());

    // 三个按钮互斥：选中一个，另外两个自动取消。
    preferRb->setChecked(true);
    QVERIFY(preferRb->isChecked());
    QVERIFY(!defaultRb->isChecked());
    QVERIFY(!avoidRb->isChecked());
    QCOMPARE(service.value(core::kGrabSettingSilentCarMode).toInt(), int(ESILENTCARPREFER));

    avoidRb->setChecked(true);
    QVERIFY(avoidRb->isChecked());
    QVERIFY(!preferRb->isChecked());
    QCOMPARE(service.value(core::kGrabSettingSilentCarMode).toInt(), int(ESILENTCARAVOID));

    defaultRb->setChecked(true);
    QVERIFY(defaultRb->isChecked());
    QVERIFY(!avoidRb->isChecked());
    QCOMPARE(service.value(core::kGrabSettingSilentCarMode).toInt(), int(ESILENTCARNONE));

    // 重新构建页面时，初值必须来自模型（而不是又回到默认）。
    config.grabSetting.silentCarMode = ESILENTCARAVOID;
    QTabWidget tab2;
    app::GrabSettingsPage page2(service, &config, nullptr);
    page2.build(&tab2);
    QRadioButton *restored = nullptr;
    for (QRadioButton *rb : tab2.findChildren<QRadioButton *>()) {
        if (rb->text() == QStringLiteral("不分配静音车厢")) {
            restored = rb;
        }
    }
    QVERIFY(restored != nullptr);
    QVERIFY(restored->isChecked());
}

void TstWidgets::qtTranslatorLoadFromDirAndMissingDirReturnsNull()
{
    // 搜索目录至少包含 <程序目录>/translations 结尾的候选，且非空。
    const QStringList searchDirs = app::qtTranslatorSearchDirs();
    QVERIFY(!searchDirs.isEmpty());
    bool hasTranslationsLeaf = false;
    for (const QString &d : searchDirs) {
        if (d.endsWith(QLatin1String("/translations"))) {
            hasTranslationsLeaf = true;
        }
    }
    QVERIFY(hasTranslationsLeaf);

    // 找到 Qt 安装自带的真实 qtbase_zh_CN.qm 作为测试源文件。
    QString qmSrc;
    for (const QString &dir : QLibraryInfo::paths(QLibraryInfo::TranslationsPath)) {
        const QString candidate = QDir(dir).filePath(QStringLiteral("qtbase_zh_CN.qm"));
        if (QFileInfo::exists(candidate)) {
            qmSrc = candidate;
            break;
        }
    }
    QVERIFY2(!qmSrc.isEmpty(), "Qt installation must ship qtbase_zh_CN.qm for M31 verification");

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString pkgTranslations = tmp.path() + QStringLiteral("/pkg/translations");
    QVERIFY(QDir().mkpath(pkgTranslations));
    QVERIFY(QFile::copy(qmSrc, pkgTranslations + QStringLiteral("/qtbase_zh_CN.qm")));
    // 合并名兜底：windeployqt 只产出 qt_zh_CN.qm（内容与 qtbase 同源）的目录也能命中。
    const QString mergedTranslations = tmp.path() + QStringLiteral("/merged/translations");
    QVERIFY(QDir().mkpath(mergedTranslations));
    QVERIFY(QFile::copy(qmSrc, mergedTranslations + QStringLiteral("/qt_zh_CN.qm")));
    const QString emptyDir = tmp.path() + QStringLiteral("/empty/translations");
    QVERIFY(QDir().mkpath(emptyDir));

    // 纯空目录加载失败返回 nullptr，不遗留半初始化翻译器。
    QVERIFY(!app::loadQtBaseTranslator(QStringList{emptyDir}));

    // 首目录失败时继续尝试后续 <pkg>/translations 候选并成功命中。
    QString loadedFile;
    std::unique_ptr<QTranslator> tr =
        app::loadQtBaseTranslator(QStringList{emptyDir, pkgTranslations}, &loadedFile);
    QVERIFY(tr != nullptr);
    QVERIFY(QFileInfo::exists(loadedFile));
    tr.reset();

    // 只有合并名 qt_zh_CN.qm 的目录：兜底加载成功且 loadedFile 指向该文件。
    QString mergedLoadedFile;
    std::unique_ptr<QTranslator> mergedTr =
        app::loadQtBaseTranslator(QStringList{mergedTranslations}, &mergedLoadedFile);
    QVERIFY(mergedTr != nullptr);
    QCOMPARE(mergedLoadedFile, QDir(mergedTranslations).filePath(QStringLiteral("qt_zh_CN.qm")));

    // 安装合并名翻译后 Qt 标准按钮 QDialogButtonBox::Close 显示中文而不是英文 Close。
    QCoreApplication::installTranslator(mergedTr.get());
    QString closeText;
    {
        QDialogButtonBox box(QDialogButtonBox::Close);
        QAbstractButton *btn = box.button(QDialogButtonBox::Close);
        QVERIFY(btn != nullptr);
        closeText = btn->text();
    }
    QCoreApplication::removeTranslator(mergedTr.get());
    QVERIFY(!closeText.isEmpty());
    QVERIFY(closeText != QLatin1String("Close"));
    QVERIFY(closeText.contains(QChar(0x5173))); // “关”
}

namespace {
class RecordingOrderFlowService : public FakeOrderFlowService
{
public:
    void setSelectedPassengerNames(const QStringList &names) override
    {
        lastNames = names;
        ++pushCount;
    }
    void setSelectedPassengerItems(const QList<core::Passenger> &items) override
    {
        lastItems = items;
    }

    QStringList lastNames;
    QList<core::Passenger> lastItems;
    int pushCount = 0;
};

QPushButton *findButtonByAccessible(QWidget *root, const QString &name)
{
    for (QPushButton *b : root->findChildren<QPushButton *>()) {
        if (b->accessibleName() == name) {
            return b;
        }
    }
    return nullptr;
}
} // namespace

void TstWidgets::tableRefreshSelectionRemapAndSortStayConsistent()
{
    ConfigData config;
    core::ConfigService configService;
    net::NetworkExecutor executor;
    FakeQueryService query;
    RecordingOrderFlowService orderFlow;
    SelectionPanel panel(&executor, &query, nullptr, &orderFlow, &config, configService, nullptr);
    panel.setUp();
    core::LogBus log;
    app::TrainTableController controller(&panel, &config, &log, nullptr);
    controller.setShowPriceProvider([]() { return false; });
    controller.view()->resize(900, 480);

    core::TicketQueryResult qr;
    qr.stationMap.insert(QStringLiteral("BJP"), QStringLiteral("北京"));
    qr.stationMap.insert(QStringLiteral("SHH"), QStringLiteral("上海"));
    // G103 在最前（行 0），G101 第二行；随后选中 G101 并刷新掉 G101。
    qr.trains.append(makeWidgetTestRawTrain(QStringLiteral("G103"), QStringLiteral("09:00")));
    qr.trains.append(makeWidgetTestRawTrain(QStringLiteral("G101"), QStringLiteral("07:00")));
    controller.present(qr);

    QAbstractItemModel *model = controller.view()->model();
    QCOMPARE(model->rowCount(), 2);
    // setRowCount 未被 blockSignals 吞掉：视图行索引映射有效。
    QVERIFY(controller.view()->indexAt(QPoint(5, 5)).isValid()
            || controller.view()->indexAt(QPoint(5, 20)).isValid()
            || model->itemData(model->index(0, ETRAINNOCOL)).value(Qt::DisplayRole).isValid());

    const auto rowKey = [&](int row) {
        return core::trainLabel(
            model->index(row, ETRAINNOCOL).data(Qt::DisplayRole).toString(),
            model->index(row, EFROMSTATIONCOL).data(Qt::DisplayRole).toString(),
            model->index(row, ETOSTATIONCOL).data(Qt::DisplayRole).toString());
    };
    core::TrainIdentifyKey keyG101;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, ETRAINNOCOL).data(Qt::DisplayRole).toString() == QLatin1String("G101")) {
            keyG101 = rowKey(r);
        }
    }
    QVERIFY(!keyG101.isEmpty());
    panel.selectTrain(keyG101);
    // selectTrain 触发 trainsChanged -> refreshSelectedRows。
    bool selectedRowFound = false;
    for (int r = 0; r < model->rowCount(); ++r) {
        const bool marked = model->index(r, EREMARKCOL).data(RemarkSelectedRole).toBool();
        const bool hasCheck = !model->index(r, ETRAINNOCOL).data(Qt::DecorationRole).isNull()
                              && !model->index(r, ETRAINNOCOL).data(Qt::DecorationRole).value<QIcon>().isNull();
        if (rowKey(r) == keyG101) {
            QVERIFY(marked);
            QVERIFY(hasCheck);
            selectedRowFound = true;
        } else {
            QVERIFY(!marked);
        }
    }
    QVERIFY(selectedRowFound);

    // 场景 1：选中车次 G101 从结果消失，行 0 复用为另一趟车（同文本长度/行数）。
    core::TicketQueryResult qrOther;
    qrOther.stationMap = qr.stationMap;
    qrOther.trains.append(makeWidgetTestRawTrain(QStringLiteral("G201"), QStringLiteral("08:00")));
    qrOther.trains.append(makeWidgetTestRawTrain(QStringLiteral("G105"), QStringLiteral("10:00")));
    controller.present(qrOther);
    QCOMPARE(model->rowCount(), 2);
    for (int r = 0; r < model->rowCount(); ++r) {
        // 行复用绝不能把旧选中行的勾/背景/RemarkSelectedRole 串到新车上。
        QVERIFY(!model->index(r, EREMARKCOL).data(RemarkSelectedRole).toBool());
        QVERIFY(model->index(r, ETRAINNOCOL).data(Qt::DecorationRole).value<QIcon>().isNull());
        QVERIFY(model->index(r, EREMARKCOL).data(Qt::BackgroundRole).isNull()
                || !model->index(r, EREMARKCOL).data(Qt::BackgroundRole).canConvert<QBrush>()
                || model->index(r, EREMARKCOL).data(Qt::BackgroundRole).value<QBrush>().style() == Qt::NoBrush);
    }

    // 场景 2：选中车次 G101 重新出现但排在不同位置，且排序开启后仍跟随车次键而非行号。
    core::TicketQueryResult qrMixed;
    qrMixed.stationMap = qr.stationMap;
    qrMixed.trains.append(makeWidgetTestRawTrain(QStringLiteral("G201"), QStringLiteral("08:00")));
    qrMixed.trains.append(makeWidgetTestRawTrain(QStringLiteral("G101"), QStringLiteral("12:30")));
    qrMixed.trains.append(makeWidgetTestRawTrain(QStringLiteral("G105"), QStringLiteral("06:45")));
    controller.present(qrMixed);
    QCOMPARE(model->rowCount(), 3);

    controller.view()->sortByColumn(ETRAINNOCOL, Qt::AscendingOrder);
    QStringList sortedCodes;
    int g101Row = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        const QString code = model->index(r, ETRAINNOCOL).data(Qt::DisplayRole).toString();
        sortedCodes << code;
        if (code == QLatin1String("G101")) {
            g101Row = r;
        }
        const bool expectedMark = (code == QLatin1String("G101"));
        QCOMPARE(model->index(r, EREMARKCOL).data(RemarkSelectedRole).toBool(), expectedMark);
    }
    QVERIFY(g101Row >= 0);
    QStringList expectedSorted = sortedCodes;
    expectedSorted.sort(Qt::CaseSensitive);
    QCOMPARE(sortedCodes, expectedSorted);

    // 场景 3：抢票流程活跃时（m_flowActive=true）present 不得改写 SelectionModel 已知车次。
    controller.setFlowActive(true);
    core::TicketQueryResult qrDuringFlow;
    qrDuringFlow.stationMap = qr.stationMap;
    qrDuringFlow.trains.append(makeWidgetTestRawTrain(QStringLiteral("G999"), QStringLiteral("15:00")));
    controller.present(qrDuringFlow);
    QCOMPARE(model->rowCount(), 1);
    QVERIFY(!panel.selection()->knownTrains().contains(
        core::trainLabel(QStringLiteral("G999"), QStringLiteral("北京"), QStringLiteral("上海"))));
}

void TstWidgets::selectionPanelInteractiveSummariesButtonsAndPush()
{
    ConfigData config;
    core::ConfigService configService;
    configService.setValue(core::kCandidateSettingCandidateTicket, false);
    configService.setValue(core::kPaySettingActivePay, false);
    net::NetworkExecutor executor;
    FakeQueryService query;
    RecordingOrderFlowService orderFlow;
    QWidget dialogParent;

    SelectionPanel panel(&executor, &query, nullptr, &orderFlow, &config, configService, &dialogParent);
    panel.setUp();
    panel.widget()->resize(680, 280);
    panel.widget()->show();

    const QList<QLabel *> values = panel.widget()->findChildren<QLabel *>(QStringLiteral("checklistValue"));
    QCOMPARE(values.size(), 6);
    QLabel *passengerLabel = values.at(0);
    QLabel *trainLabelWidget = values.at(1);
    QLabel *seatTypeLabel = values.at(2);
    QLabel *seatLabel = values.at(3);
    QLabel *candidateLabel = values.at(4);
    QLabel *payLabel = values.at(5);
    QVERIFY(passengerLabel && trainLabelWidget && seatTypeLabel && seatLabel && candidateLabel && payLabel);

    // 初始三行必填摘要与选座/铺摘要为未选择文案，完整文本在 tooltip。
    QVERIFY(passengerLabel->toolTip().startsWith(QStringLiteral("未选择（可选 ")));
    QVERIFY(trainLabelWidget->toolTip().startsWith(QStringLiteral("未选择（可选 ")));
    QCOMPARE(seatLabel->toolTip(), SelectionPanel::checklistUnselectedText(0));

    // 全部「编辑」按钮可用且接入真实交互。
    const QStringList editNames = {
        QStringLiteral("编辑乘车人"), QStringLiteral("编辑车次"), QStringLiteral("编辑席别"),
        QStringLiteral("编辑选座/铺"), QStringLiteral("编辑候补设置"), QStringLiteral("编辑支付设置"),
    };
    for (const QString &name : editNames) {
        QPushButton *b = findButtonByAccessible(panel.widget(), name);
        QVERIFY2(b != nullptr, qPrintable(name));
        QVERIFY2(b->isEnabled(), qPrintable(name));
    }

    QSignalSpy settingsSpy(&panel, &SelectionPanel::settingsPageRequested);
    findButtonByAccessible(panel.widget(), QStringLiteral("编辑候补设置"))->click();
    findButtonByAccessible(panel.widget(), QStringLiteral("编辑支付设置"))->click();
    QCOMPARE(settingsSpy.count(), 2);
    QCOMPARE(settingsSpy.at(0).at(0).toString(), QStringLiteral("candidate"));
    QCOMPARE(settingsSpy.at(1).at(0).toString(), QStringLiteral("pay"));

    findButtonByAccessible(panel.widget(), QStringLiteral("编辑乘车人"))->click();
    QVERIFY(panel.passengerDialog()->isVisible());
    panel.passengerDialog()->hide();

    // 选择变更同步到模型并刷新三行摘要 + 选座摘要 + 网络推送（经真实 NetworkExecutor）。
    const core::Passenger passenger = makePassenger(
        QStringLiteral("李测试"), QStringLiteral("110101199003070022"),
        QStringLiteral("1"), QStringLiteral("成人"));
    panel.passengerDialog()->addSelectedPassenger(passenger);
    panel.selection()->setSeatTypes(QStringList{QStringLiteral("二等座")});
    panel.selectTrain(core::trainLabel(QStringLiteral("G123"), QStringLiteral("北京"), QStringLiteral("上海")));

    QVERIFY(passengerLabel->toolTip().contains(QStringLiteral("已选 1 人")));
    QVERIFY(passengerLabel->toolTip().contains(QStringLiteral("李测试")));
    QVERIFY(trainLabelWidget->toolTip().contains(QStringLiteral("已选 1 趟")));
    QVERIFY(seatTypeLabel->toolTip().contains(QStringLiteral("已选 1 类")));
    QCOMPARE(seatLabel->toolTip(), SelectionPanel::checklistUnselectedText(1));

    QTRY_VERIFY_WITH_TIMEOUT(orderFlow.pushCount >= 1, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(orderFlow.lastNames, panel.passengers(), 3000);
    QVERIFY(orderFlow.lastNames.join(QStringLiteral(",")).contains(QStringLiteral("李测试")));
    QCOMPARE(orderFlow.lastItems.size(), 1);

    // 缺项标红 / 清除标红与按钮启用态互不破坏。
    panel.markMissing(QStringList{QStringLiteral("passenger"), QStringLiteral("train")});
    QVERIFY(passengerLabel->property("error").toBool());
    QVERIFY(trainLabelWidget->property("error").toBool());
    QVERIFY(!seatTypeLabel->property("error").toBool());
    panel.clearFieldErrors();
    QVERIFY(!passengerLabel->property("error").toBool());
    QVERIFY(!trainLabelWidget->property("error").toBool());

    // 可选步骤只读状态随配置刷新。
    configService.setValue(core::kCandidateSettingCandidateTicket, true);
    configService.setValue(core::kCandidateSettingOnlyCandidate, true);
    configService.setValue(core::kPaySettingActivePay, true);
    panel.refreshOptionalState();
    QVERIFY(candidateLabel->toolTip().contains(QStringLiteral("只候补")));
    QVERIFY(candidateLabel->accessibleName().contains(QStringLiteral("候补购票状态")));
    QVERIFY(payLabel->toolTip().contains(QStringLiteral("启用")));
    panel.widget()->hide();
}

void TstWidgets::applyShowTypeKeepsInvalidRowsIntact()
{
    ConfigData config;
    core::LogBus log;
    app::TrainTableController controller(nullptr, &config, &log, nullptr);
    controller.setShowPriceProvider([]() { return false; });
    controller.view()->resize(900, 400);

    core::TrainRow validRow;
    validRow.trainCode = QStringLiteral("G1");
    validRow.trainNo = QStringLiteral("NO1");
    validRow.fromStationName = QStringLiteral("北京");
    validRow.toStationName = QStringLiteral("上海");
    validRow.startTime = QStringLiteral("08:00");
    validRow.duration = QStringLiteral("04:00");
    core::TrainSeatCell seat;
    seat.bucket = core::PriceBucket::Second;
    seat.text = QStringLiteral("有");
    seat.hasText = true;
    seat.hasPrice = true;
    seat.price = 553.0;
    validRow.seats = {seat};

    core::TrainRow invalidRow;
    invalidRow.trainCode = QStringLiteral("G9");
    invalidRow.trainNo = QStringLiteral("NO9");
    invalidRow.fromStationName = QStringLiteral("北京");
    invalidRow.toStationName = QStringLiteral("上海");
    invalidRow.invalid = true;
    invalidRow.remark = QStringLiteral("列车运行图调整");

    core::TrainRowResult result;
    result.rows = {validRow};
    result.invalidRows = {invalidRow};
    result.totalCount = 2;
    result.shownCount = 2;
    controller.showRows(result);

    QAbstractItemModel *model = controller.view()->model();
    QCOMPARE(model->rowCount(), 2);
    int invalidModelRow = -1;
    int validSeatCol = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->data(model->index(r, ETRAINNOCOL), Qt::DisplayRole).toString() == QLatin1String("G9")) {
            invalidModelRow = r;
        }
        for (int c = ESPECIALSEATCOL; c < EREMARKCOL; ++c) {
            if (model->data(model->index(r, c), Qt::DisplayRole).toString() == QStringLiteral("有")) {
                validSeatCol = c;
            }
        }
    }
    QVERIFY(invalidModelRow >= 0);
    QVERIFY(validSeatCol > 0);

    struct Snapshot {
        QString display;
        QColor color;
        QString tip;
        qlonglong sortKey = 0;
    };
    QHash<int, Snapshot> before;
    for (int c = ESPECIALSEATCOL; c < EREMARKCOL; ++c) {
        const QModelIndex idx = model->index(invalidModelRow, c);
        Snapshot s;
        s.display = model->data(idx, Qt::DisplayRole).toString();
        s.color = model->data(idx, Qt::ForegroundRole).value<QBrush>().color();
        s.tip = model->data(idx, Qt::ToolTipRole).toString();
        s.sortKey = model->data(idx, ETRAINTABLESORTROLE).toLongLong();
        before.insert(c, s);
        QCOMPARE(s.display, QStringLiteral("--"));
        QCOMPARE(s.sortKey, static_cast<qlonglong>(kInvalidRowSortKey));
        QVERIFY(s.tip.contains(QStringLiteral("暂停发售")));
    }

    // 开启显示票价：无效行每个席别列显示、配色、提示与沉底排序键全部保持原样。
    controller.applyShowType(true);
    for (auto it = before.begin(); it != before.end(); ++it) {
        const QModelIndex idx = model->index(invalidModelRow, it.key());
        QCOMPARE(model->data(idx, Qt::DisplayRole).toString(), it.value().display);
        QCOMPARE(model->data(idx, Qt::ForegroundRole).value<QBrush>().color(), it.value().color);
        QCOMPARE(model->data(idx, Qt::ToolTipRole).toString(), it.value().tip);
        QCOMPARE(model->data(idx, ETRAINTABLESORTROLE).toLongLong(), it.value().sortKey);
    }
    // 普通席别列确实切到了票价（证明切换本身生效，不是整表被跳过）。
    bool priceShown = false;
    for (int r = 0; r < model->rowCount(); ++r) {
        const QString t = model->data(model->index(r, validSeatCol), Qt::DisplayRole).toString();
        if (t.contains(QStringLiteral("553"))) {
            priceShown = true;
        }
    }
    QVERIFY(priceShown);

    // 切回余票：无效行也不得变成普通黑色 “--” 或丢失沉底排序键。
    controller.applyShowType(false);
    for (auto it = before.begin(); it != before.end(); ++it) {
        const QModelIndex idx = model->index(invalidModelRow, it.key());
        QCOMPARE(model->data(idx, Qt::DisplayRole).toString(), it.value().display);
        QCOMPARE(model->data(idx, Qt::ForegroundRole).value<QBrush>().color(), it.value().color);
        QCOMPARE(model->data(idx, Qt::ToolTipRole).toString(), it.value().tip);
        QCOMPARE(model->data(idx, ETRAINTABLESORTROLE).toLongLong(), it.value().sortKey);
    }
}

void TstWidgets::tableSortMigratesWhenColumnHiddenAndKnownTrainsReplaced()
{
    ConfigData config;
    core::ConfigService configService;
    configService.setValue(core::kCandidateSettingCandidateTicket, false);
    configService.setValue(core::kPaySettingActivePay, false);
    net::NetworkExecutor executor;
    FakeQueryService query;
    RecordingOrderFlowService orderFlow;
    SelectionPanel panel(&executor, &query, nullptr, &orderFlow, &config, configService, nullptr);
    panel.setUp();
    core::LogBus log;
    app::TrainTableController controller(&panel, &config, &log, nullptr);
    controller.setShowPriceProvider([]() { return false; });
    controller.view()->resize(1000, 500);
    controller.setDetailMode(true);

    core::TicketQueryResult qr1;
    qr1.stationMap.insert(QStringLiteral("BJP"), QStringLiteral("北京"));
    qr1.stationMap.insert(QStringLiteral("SHH"), QStringLiteral("上海"));
    qr1.trains.append(makeWidgetTestRawTrain(QStringLiteral("G103"), QStringLiteral("09:00")));
    qr1.trains.append(makeWidgetTestRawTrain(QStringLiteral("G101"), QStringLiteral("07:00")));
    controller.present(qr1);

    const core::TrainIdentifyKey keyG101 = core::trainLabel(QStringLiteral("G101"),
                                                           QStringLiteral("北京"), QStringLiteral("上海"));
    const core::TrainIdentifyKey keyG103 = core::trainLabel(QStringLiteral("G103"),
                                                           QStringLiteral("北京"), QStringLiteral("上海"));
    QVERIFY(panel.selection()->knownTrains().contains(keyG101));
    QVERIFY(panel.selection()->knownTrains().contains(keyG103));

    QSignalSpy knownSpy(panel.selection(), &SelectionModel::knownTrainsChanged);
    panel.selectTrain(keyG101);

    // 第二轮只剩 G103（比如时段/类型筛选后 listable 集合变小），旧候选被剔除，
    // 但已选的 G101 保留选中并在车次弹窗标灰“本轮无此车次”。
    core::TicketQueryResult qr2;
    qr2.stationMap = qr1.stationMap;
    qr2.trains.append(makeWidgetTestRawTrain(QStringLiteral("G103"), QStringLiteral("09:00")));
    controller.present(qr2);

    QVERIFY(knownSpy.count() >= 1);
    QVERIFY(panel.selection()->knownTrains().contains(keyG103));
    QVERIFY(!panel.selection()->knownTrains().contains(keyG101));
    QVERIFY(panel.selection()->trainSet().contains(keyG101));

    // 模型 knownTrains 变化同步发 selectionChanged，TrainNoDialog 已自动 renderFromSnapshot。
    TrainNoDialog *dialog = panel.trainNoDialog();
    QListWidget *rightList = dialog->findChild<QListWidget *>(QStringLiteral("doubleListRight"));
    QVERIFY(rightList != nullptr);
    QListWidgetItem *keptItem = nullptr;
    for (int i = 0; i < rightList->count(); ++i) {
        if (rightList->item(i)->text().contains(QStringLiteral("G101"))) {
            keptItem = rightList->item(i);
        }
    }
    QVERIFY(keptItem != nullptr);
    QVERIFY(keptItem->text().contains(QStringLiteral("本轮无此车次")));
    QVERIFY(keptItem->flags() & Qt::ItemIsEnabled);
    QVERIFY(keptItem->text().contains(QStringLiteral("G101")));

    // 再次回到可选集合：灰色/后缀提示随快照指纹变化解除。
    controller.present(qr1);
    bool foundBack = false;
    for (int i = 0; i < rightList->count(); ++i) {
        QListWidgetItem *it = rightList->item(i);
        if (it->text().contains(QStringLiteral("G101"))) {
            foundBack = true;
            QVERIFY(!it->text().contains(QStringLiteral("本轮无此车次")));
        }
    }
    QVERIFY(foundBack);

    // 席别列排序后切精简模式，排序列迁到可见的 ETRAINNOCOL，不换成摘要列。
    controller.view()->sortByColumn(ESECONDPRISEATCOL, Qt::DescendingOrder);
    QHeaderView *header = controller.view()->horizontalHeader();
    QCOMPARE(header->sortIndicatorSection(), ESECONDPRISEATCOL);

    controller.setDetailMode(false);
    QVERIFY(controller.view()->isColumnHidden(ESECONDPRISEATCOL));
    const int migratedColumn = header->sortIndicatorSection();
    QVERIFY(!controller.view()->isColumnHidden(migratedColumn));
    QCOMPARE(migratedColumn, ESTARTTIMECOL);
    QCOMPARE(header->sortIndicatorOrder(), Qt::DescendingOrder);

    // 恢复表头状态路径：恢复一个排序列被隐藏的表头状态同样收敛。
    header->setSortIndicator(ESECONDPRISEATCOL, Qt::AscendingOrder);
    const QByteArray compactState = controller.saveHeaderState();
    controller.setDetailMode(true);
    QVERIFY(!controller.view()->isColumnHidden(ESECONDPRISEATCOL));
    controller.setDetailMode(false);
    controller.restoreHeaderState(compactState);
    const int restoredColumn = header->sortIndicatorSection();
    QVERIFY(!controller.view()->isColumnHidden(restoredColumn));
    QCOMPARE(restoredColumn, ESTARTTIMECOL);
}

void TstWidgets::queryPanelCompactMoreMenuIncludesExtraActionAndSyncsEnabled()
{
    QueryPanelFixture f;
    QPushButton extra(QStringLiteral("起售查询"));
    extra.setAccessibleName(QStringLiteral("起售查询"));
    f.panel.appendWidget(&extra);

    QToolButton *morePb = f.panel.widget()->findChild<QToolButton *>(QStringLiteral("moreButton"));
    QVERIFY(morePb != nullptr);
    QMenu *moreMenu = morePb->menu();
    QVERIFY(moreMenu != nullptr);

    QAction *extraAction = nullptr;
    for (QAction *a : moreMenu->actions()) {
        if (a->text() == QStringLiteral("起售查询")) {
            extraAction = a;
        }
    }
    QVERIFY(extraAction != nullptr);

    f.panel.setCompact(true);
    QVERIFY(extra.isHidden());
    QVERIFY(!morePb->isHidden());

    // 菜单触发等价点击原按钮（原按钮即使隐藏也可通过 click 触发其信号）。
    QSignalSpy clickedSpy(&extra, &QPushButton::clicked);
    extraAction->trigger();
    QCOMPARE(clickedSpy.count(), 1);

    // 忙态下菜单入口与按钮启用态一致同步，解禁后恢复。
    f.panel.setQueryBusy(true);
    QVERIFY(!extra.isEnabled());
    QVERIFY(!extraAction->isEnabled());
    f.panel.setQueryBusy(false);
    QVERIFY(extra.isEnabled());
    QVERIFY(extraAction->isEnabled());
}

void TstWidgets::selectionSummaryPreservesTrainOrderAndBrackets()
{
    ConfigData config;
    core::ConfigService configService;
    configService.setValue(core::kCandidateSettingCandidateTicket, false);
    configService.setValue(core::kPaySettingActivePay, false);
    net::NetworkExecutor executor;
    FakeQueryService query;
    RecordingOrderFlowService orderFlow;
    SelectionPanel panel(&executor, &query, nullptr, &orderFlow, &config, configService, nullptr);
    panel.setUp();

    const core::TrainIdentifyKey g2 = core::trainLabel(QStringLiteral("G200"),
                                                       QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g1 = core::trainLabel(QStringLiteral("G100"),
                                                       QStringLiteral("天津南"), QStringLiteral("南京南"));
    // 用户先选 G200 再选 G100：字典序是 G100 在前，原顺序应为 G200 在前。
    panel.selectTrain(g2);
    panel.selectTrain(g1);

    const QList<QLabel *> values = panel.widget()->findChildren<QLabel *>(QStringLiteral("checklistValue"));
    QCOMPARE(values.size(), 6);
    const QString tip = values.at(1)->toolTip();
    const int pos2 = tip.indexOf(QStringLiteral("G200"));
    const int pos1 = tip.indexOf(QStringLiteral("G100"));
    QVERIFY(pos2 >= 0 && pos1 >= 0);
    QVERIFY2(pos2 < pos1, qPrintable(QStringLiteral("expected G200 before G100 in: %1").arg(tip)));
    QVERIFY(tip.contains(QStringLiteral("G200 (北京南 上海虹桥)")));
    QVERIFY(tip.contains(QStringLiteral("G100 (天津南 南京南)")));
    // 旧的 remove('(') 会留下裸右括号 “北京南 上海虹桥)”。
    QVERIFY(!tip.contains(QStringLiteral(" 北京南 上海虹桥)")));
    QVERIFY(!tip.contains(QStringLiteral(" 天津南 南京南)")));
}

void TstWidgets::buttonDelegateTooltipsAndHoverPressedSelectedColorsWork()
{
    QTableView view;
    QStandardItemModel model(1, 1);
    QStandardItem item(QStringLiteral("预订"));
    item.setData(true, RemarkShowButtonRole);
    item.setData(false, RemarkSelectedRole);
    model.setItem(0, 0, &item);
    view.setModel(&model);
    ButtonDelegate delegate(&view);

    auto paintColor = [&](const QStyleOptionViewItem &option) {
        QImage image(96, 32, QImage::Format_ARGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        delegate.paint(&painter, option, model.index(0, 0));
        painter.end();
        // x=6 处于圆角按钮内、文字左侧外侧，代表按钮底色。
        return QColor::fromRgba(image.pixel(6, 16));
    };

    QStyleOptionViewItem normalOpt;
    normalOpt.rect = QRect(0, 0, 96, 32);
    normalOpt.state = QStyle::State_Enabled | QStyle::State_Raised;
    normalOpt.font = view.font();
    normalOpt.palette = view.palette();
    normalOpt.widget = &view;

    const QColor normalBg = paintColor(normalOpt);
    QStyleOptionViewItem hoverOpt = normalOpt;
    hoverOpt.state |= QStyle::State_MouseOver;
    const QColor hoverBg = paintColor(hoverOpt);
    QVERIFY(hoverBg != normalBg);

    item.setData(true, RemarkSelectedRole);
    const QColor selectedBg = paintColor(normalOpt);
    item.setData(false, RemarkSelectedRole);
    QVERIFY(selectedBg != normalBg);

    // 按下态：MouseButtonPress 后背景变为按下色；在非按钮格释放也清掉 m_pressed。
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(100, 100),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    delegate.editorEvent(&press, &model, normalOpt, model.index(0, 0));
    const QColor pressedBg = paintColor(normalOpt);
    QVERIFY(pressedBg != normalBg);
    QVERIFY(pressedBg != hoverBg);

    QStandardItem otherItem(QStringLiteral("--"));
    otherItem.setData(false, RemarkShowButtonRole);
    model.insertRow(1);
    model.setItem(1, 0, &otherItem);
    QMouseEvent releaseOther(QEvent::MouseButtonRelease, QPointF(5, 5), QPointF(105, 105),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QStyleOptionViewItem otherOpt = normalOpt;
    otherOpt.rect = QRect(0, 32, 96, 32);
    delegate.editorEvent(&releaseOther, &model, otherOpt, model.index(1, 0));
    const QColor afterReleaseBg = paintColor(normalOpt);
    QCOMPARE(afterReleaseBg, normalBg);

    // 禁用态：helpEvent 返回 true 给出原因提示，点击不触发信号。
    delegate.setButtonsEnabled(false);
    QSignalSpy clickSpy(&delegate, &ButtonDelegate::clicked);
    QMouseEvent pressDisabled(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(100, 100),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QVERIFY(!delegate.editorEvent(&pressDisabled, &model, normalOpt, model.index(0, 0)));
    QCOMPARE(clickSpy.count(), 0);
    QHelpEvent help(QEvent::ToolTip, QPoint(10, 10), QPoint(30, 30));
    QVERIFY(delegate.helpEvent(&help, &view, normalOpt, model.index(0, 0)));
    // 解锁时按下残留被清空。
    delegate.setButtonsEnabled(true);
    QCOMPARE(paintColor(normalOpt), normalBg);
}

void TstWidgets::payMultiAreaLabelSelectionSyncsPropertyAndAccessibility()
{
    MultiAreaLabel mlabel(nullptr, 4, 64, 64);
    for (int i = 0; i < 4; ++i) {
        mlabel.setAreaAccessibleName(i, QStringLiteral("方式%1").arg(i));
    }

    auto checkSelection = [&](int expectedIndex) {
        const QList<CheckedLabel *> labels = mlabel.findChildren<CheckedLabel *>();
        QCOMPARE(labels.size(), 4);
        int selectedCount = 0;
        for (int i = 0; i < labels.size(); ++i) {
            const bool prop = labels.at(i)->property("selected").toBool();
            const QString desc = labels.at(i)->accessibleDescription();
            if (i == expectedIndex) {
                QVERIFY(prop);
                QCOMPARE(desc, QStringLiteral("已选"));
                ++selectedCount;
            } else {
                QVERIFY(!prop);
                QCOMPARE(desc, QStringLiteral("未选"));
            }
        }
        QCOMPARE(selectedCount, 1);
    };

    mlabel.setAreaSelected(2);
    QCOMPARE(mlabel.areaSelected(), 2);
    checkSelection(2);

    mlabel.setAreaSelected(0);
    checkSelection(0);

    // 鼠标点击另一格也同步 selected 属性与描述，不只移动勾选覆盖图。
    const QList<CheckedLabel *> labels = mlabel.findChildren<CheckedLabel *>();
    QTest::mouseClick(labels.at(3), Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
    QCOMPARE(mlabel.areaSelected(), 3);
    checkSelection(3);
}

void TstWidgets::selectionDialogsShowGrabLockHintAndStrategyNextRoundTooltips()
{
    SelectionModel model;
    ConfigData config;
    core::ConfigService service;

    SeatTypeDialog seatType(&model, &config, service);
    seatType.setUp();
    PassengerDialog passenger(nullptr, nullptr, &model, &config, service);
    passenger.setUp();
    TrainNoDialog trainNo(&model, &config, service);
    trainNo.setUp();

    const auto enterLock = [](QDialog *d) {
        if (auto *w = qobject_cast<SeatTypeDialog *>(d)) w->enterGrabTicketMode();
        else if (auto *p = qobject_cast<PassengerDialog *>(d)) p->enterGrabTicketMode();
        else if (auto *t = qobject_cast<TrainNoDialog *>(d)) t->enterGrabTicketMode();
    };
    const auto exitLock = [](QDialog *d) {
        if (auto *w = qobject_cast<SeatTypeDialog *>(d)) w->exitGrabTicketMode();
        else if (auto *p = qobject_cast<PassengerDialog *>(d)) p->exitGrabTicketMode();
        else if (auto *t = qobject_cast<TrainNoDialog *>(d)) t->exitGrabTicketMode();
    };
    const QList<QDialog *> dialogs = {&seatType, &passenger, &trainNo};
    for (QDialog *d : dialogs) {
        QLabel *hint = d->findChild<QLabel *>(QStringLiteral("grabLockHint"));
        QVERIFY2(hint != nullptr, qPrintable(d->windowTitle()));
        QVERIFY(hint->isHidden());
        enterLock(d);
        QVERIFY(!hint->isHidden());
        QVERIFY(hint->text().contains(QStringLiteral("下一轮")));

        // DoubleList 禁用按钮带锁定原因 tooltip。
        int lockedButtonTips = 0;
        for (QPushButton *b : d->findChildren<QPushButton *>(QStringLiteral("iconButton"))) {
            if (!b->isEnabled() && b->toolTip().contains(QStringLiteral("已锁定"))) {
                ++lockedButtonTips;
            }
        }
        QVERIFY(lockedButtonTips >= 4);

        int strategyTips = 0;
        for (QRadioButton *rb : d->findChildren<QRadioButton *>()) {
            if (rb->toolTip().contains(QStringLiteral("下一轮"))) {
                ++strategyTips;
            }
        }
        QVERIFY(strategyTips >= 2);

        exitLock(d);
        QVERIFY(hint->isHidden());
        for (QRadioButton *rb : d->findChildren<QRadioButton *>()) {
            QVERIFY(rb->toolTip().isEmpty());
        }
    }
}

void TstWidgets::paySettingsPageBankNamesAndCurrentTitleSync()
{
    ConfigData config;
    core::ConfigService service;
    // 预设开启主动唤起支付 + 默认选中第 10 项（中铁银通卡枚举）。
    service.setValue(core::kPaySettingActivePay, true);
    service.setValue(core::kPaySettingPayMethod, static_cast<int>(EZHONGTIEYTPAY));

    QTabWidget tabs;
    app::PaySettingsPage page(service, &config, nullptr);
    page.build(&tabs);
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);

    MultiAreaLabel *mlabel = root->findChild<MultiAreaLabel *>(QStringLiteral("payMethodAreas"));
    QLabel *title = root->findChild<QLabel *>(QStringLiteral("payMethodTitle"));
    QCheckBox *activeCb = root->findChild<QCheckBox *>(QStringLiteral("activePayCheckBox"));
    QVERIFY(mlabel != nullptr && title != nullptr && activeCb != nullptr);
    QCOMPARE(mlabel->areaCount(), static_cast<int>(EPAYMETHODMAX));
    QCOMPARE(mlabel->areaSelected(), static_cast<int>(EZHONGTIEYTPAY));
    QCOMPARE(title->text(), QStringLiteral("支付方式（当前：中铁银通）"));
    QVERIFY(!title->isHidden());

    const auto findArea = [mlabel](const QString &name) -> CheckedLabel * {
        for (CheckedLabel *l : mlabel->findChildren<CheckedLabel *>()) {
            if (l->accessibleName() == name) {
                return l;
            }
        }
        return nullptr;
    };

    CheckedLabel *zt = findArea(QStringLiteral("中铁银通"));
    CheckedLabel *visa = findArea(QStringLiteral("VISA 国际卡"));
    QVERIFY(zt != nullptr && visa != nullptr);
    QCOMPARE(zt->toolTip(), QStringLiteral("中铁银通"));
    QCOMPARE(visa->toolTip(), QStringLiteral("VISA 国际卡"));
    QVERIFY(!findArea(QStringLiteral("中铁网络")));
    QVERIFY(!findArea(QStringLiteral("网银支付")));
    QVERIFY(zt->property("selected").toBool());
    QCOMPARE(zt->accessibleDescription(), QStringLiteral("已选"));
    QVERIFY(!visa->property("selected").toBool());
    QCOMPARE(visa->accessibleDescription(), QStringLiteral("未选"));

    // 点击 VISA 国际卡 -> 配置写入 EVISAPAY、可见标题和全部格子的读屏描述同步更新。
    QTest::mouseClick(visa, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
    QCOMPARE(service.value(core::kPaySettingPayMethod).toInt(), static_cast<int>(EVISAPAY));
    QCOMPARE(title->text(), QStringLiteral("支付方式（当前：VISA 国际卡）"));
    QCOMPARE(visa->accessibleDescription(), QStringLiteral("已选"));
    QCOMPARE(zt->accessibleDescription(), QStringLiteral("未选"));
    int selectedCount = 0;
    for (CheckedLabel *l : mlabel->findChildren<CheckedLabel *>()) {
        if (l->accessibleDescription() == QStringLiteral("已选")) {
            ++selectedCount;
        }
    }
    QCOMPARE(selectedCount, 1);

    // 程序化选中同样走 syncSelectionState，不让描述停留在旧值。
    mlabel->setAreaSelected(EZHONGTIEYTPAY);
    QCOMPARE(zt->accessibleDescription(), QStringLiteral("已选"));
    QCOMPARE(visa->accessibleDescription(), QStringLiteral("未选"));

    // 关闭主动唤起支付时标题与图标栅格一起隐藏。
    activeCb->setChecked(false);
    QVERIFY(mlabel->isHidden());
    QVERIFY(title->isHidden());
    activeCb->setChecked(true);
    QVERIFY(!mlabel->isHidden());
    QVERIFY(!title->isHidden());
}

void TstWidgets::seatCandidateFlipRefreshesColorInWriteRow()
{
    ConfigData config;
    core::LogBus log;
    app::TrainTableController controller(nullptr, &config, &log, nullptr);
    bool showPrice = false;
    controller.setShowPriceProvider([&showPrice]() { return showPrice; });
    controller.view()->resize(900, 400);

    core::TrainRow row;
    row.trainCode = QStringLiteral("G123");
    row.trainNo = QStringLiteral("NO123");
    row.fromStationName = QStringLiteral("北京");
    row.toStationName = QStringLiteral("上海");
    row.startTime = QStringLiteral("08:00");
    row.duration = QStringLiteral("04:00");

    core::TrainSeatCell seat;
    seat.bucket = core::PriceBucket::Second;
    seat.text = QStringLiteral("候补");
    seat.hasText = true;
    seat.hasPrice = true;
    seat.price = 100.0;
    seat.candidateAllowed = false;
    row.seats = {seat};

    core::TrainRowResult result;
    result.rows = {row};
    result.totalCount = 1;
    result.shownCount = 1;
    controller.showRows(result);

    QAbstractItemModel *model = controller.view()->model();
    int modelRow = -1;
    int seatCol = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->data(model->index(r, ETRAINNOCOL), Qt::DisplayRole).toString() == QLatin1String("G123")) {
            modelRow = r;
        }
        for (int c = ESPECIALSEATCOL; c < EREMARKCOL; ++c) {
            if (model->data(model->index(r, c), Qt::DisplayRole).toString() == QStringLiteral("候补")) {
                seatCol = c;
            }
        }
    }
    QVERIFY(modelRow >= 0 && seatCol >= 0);
    const QModelIndex idx = model->index(modelRow, seatCol);

    // 初始不可候补：“候补”文字为灰色 kGray。
    QCOMPARE(model->data(idx, Qt::ForegroundRole).value<QBrush>().color(), QColor(95, 107, 122));

    // 文本仍是“候补”但 candidateAllowed 翻转为 true：颜色必须刷新为橙色 kOrange。
    row.seats[0].candidateAllowed = true;
    result.rows = {row};
    controller.showRows(result);
    QCOMPARE(model->data(idx, Qt::DisplayRole).toString(), QStringLiteral("候补"));
    QCOMPARE(model->data(idx, Qt::ForegroundRole).value<QBrush>().color(), QColor(161, 74, 8));

    // 再翻回不可候补：回到灰色。
    row.seats[0].candidateAllowed = false;
    result.rows = {row};
    controller.showRows(result);
    QCOMPARE(model->data(idx, Qt::ForegroundRole).value<QBrush>().color(), QColor(95, 107, 122));

    // 若处于“显示票价且有价”模式，前景色应交给票价色管理而不是席别余票色。
    showPrice = true;
    row.seats[0].showPrice = true;
    row.seats[0].candidateAllowed = false;
    row.seats[0].price = 168.0;
    result.rows = {row};
    controller.showRows(result);
    row.seats[0].candidateAllowed = true;
    result.rows = {row};
    controller.showRows(result);
    QCOMPARE(model->data(idx, Qt::ForegroundRole).value<QBrush>().color(),
             app::TrainTableWidget::priceBrush().color());
}

void TstWidgets::lineChartHidesEmptyLegendByDefault()
{
    // 独立对话框不调用 legendHide() 也不得露出空图例。
    LineChartView chart;
    QChartView *cv = chart.findChild<QChartView *>();
    QVERIFY(cv != nullptr && cv->chart() != nullptr);
    QVERIFY(!cv->chart()->legend()->isVisible());
    chart.setTitle(QStringLiteral("时延统计"));
    chart.setXSeriesTitle(QStringLiteral("过去 4 小时"));
    QVERIFY(!cv->chart()->legend()->isVisible());
}

void TstWidgets::completerPopupMinWidthAndNoMatchPlaceholder()
{
    StationDirectory dir;
    dir.entries.append({QByteArray("北京"), QByteArray("VAP"), QByteArray("beijing"), QByteArray("bj")});
    dir.entries.append({QByteArray("北京南"), QByteArray("VNP"), QByteArray("beijingnan"), QByteArray("bjn")});

    CompleteEdit edit;
    InputCompleter *ic = new InputCompleter(StationCompletionIndex::build(dir), &edit);
    edit.setCompleter(ic);
    edit.resize(105, 28);
    edit.show();
    edit.setFocus();
    QApplication::processEvents();

    QTest::keyClicks(&edit, QStringLiteral("bj"));
    QApplication::processEvents();
    QVERIFY(ic->popup() != nullptr && ic->popup()->isVisible());
    QVERIFY(ic->popup()->minimumWidth() >= 260);
    QVERIFY(ic->popup()->width() >= 260);
    QVERIFY(!ic->isPlaceholderVisible());

    // 零匹配时弹出占位项，但占位项不可选中、Enter 不会把它写回输入框。
    edit.selectAll();
    QTest::keyClicks(&edit, QStringLiteral("zzzznotfound"));
    QApplication::processEvents();
    QVERIFY(!edit.text().isEmpty());
    QVERIFY(ic->isPlaceholderVisible());
    QVERIFY(ic->popup()->isVisible());
    QCOMPARE(ic->completionModel()->rowCount(), 1);
    const QModelIndex placeholderIdx = ic->completionModel()->index(0, 0);
    QVERIFY(!(ic->completionModel()->flags(placeholderIdx) & Qt::ItemIsSelectable));

    const QString typed = edit.text();
    QTest::keyClick(&edit, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(edit.text(), typed);
    QVERIFY(!ic->popup()->isVisible());

    // 即使外部误发 activated 占位文案，也不会污染输入框或触发站名提交。
    emit ic->activated(ic->placeholderText());
    QCOMPARE(edit.text(), typed);

    // 恢复有匹配前缀后恢复正常可选候选。
    edit.setFocus();
    edit.selectAll();
    QTest::keyClicks(&edit, QStringLiteral("bj"));
    QApplication::processEvents();
    QVERIFY(!ic->isPlaceholderVisible());
    QVERIFY(ic->completionModel()->rowCount() >= 2);
    QVERIFY(ic->completionModel()->flags(ic->completionModel()->index(0, 0)) & Qt::ItemIsSelectable);
    edit.hide();
}

void TstWidgets::sellTimeDialogPresentationAndRelayHourBoundary()
{
    ConfigData config;
    FakeSaleTimeServiceForWidgetsTest query;
    net::NetworkExecutor executor;
    SellTimeQueryDialog dialog(&executor, &query, &config);

    QCOMPARE(dialog.windowTitle(), QStringLiteral("起售时间查询"));
    QVERIFY(!dialog.windowIcon().isNull());
    CompleteEdit *edit = dialog.findChild<CompleteEdit *>(QStringLiteral("sellTimeStationEdit"));
    QLabel *statusLabel = dialog.findChild<QLabel *>(QStringLiteral("sellTimeStatusLabel"));
    QTableWidget *table = dialog.findChild<QTableWidget *>(QStringLiteral("sellTimeResultTable"));
    QLineEdit *filter = dialog.findChild<QLineEdit *>(QStringLiteral("sellTimeResultFilter"));
    QVERIFY(edit != nullptr && statusLabel != nullptr && table != nullptr && filter != nullptr);
    QVERIFY(table->isSortingEnabled());
    QVERIFY(!edit->accessibleName().isEmpty());
    QVERIFY(edit->parentWidget() != nullptr);
    bool buddyFound = false;
    for (QLabel *la : dialog.findChildren<QLabel *>()) {
        if (la->text().contains(QStringLiteral("起售车站"))) {
            buddyFound = la->buddy() == edit;
        }
    }
    QVERIFY(buddyFound);

    QVERIFY(statusLabel->objectName() != QStringLiteral("formError"));
    QVERIFY(statusLabel->wordWrap());
    QVERIFY(dialog.minimumWidth() >= 450);

    // Enter 只触发一轮查询（不会叠加默认按钮 click 导致重复 generation 跳两次）。
    dialog.setStationCodeResolver([](const QString &) { return QStringLiteral("VAP"); });
    dialog.setQueryText(QStringLiteral("北京"));
    dialog.show();
    edit->setFocus();
    QApplication::processEvents();
    QTest::keyClick(edit, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(query.lastScNameGeneration, quint64(1));

    // 0/59/60/61/120 分钟格式化为 0分钟 / 59分钟 / 1小时0分钟 / 1小时1分钟 / 2小时0分钟，
    // 结果落在结构化表格的「同城换乘时间参考」列中。
    core::SaleTimeStations stations;
    stations.codeToName.insert(QStringLiteral("VAP"), QStringLiteral("北京"));
    stations.codeToName.insert(QStringLiteral("SHH"), QStringLiteral("北京南"));
    dialog.queryScNameReply(1, stations);

    core::SaleTimeCatalog catalog;
    catalog.ok = true;
    catalog.saleTimeByStationCode.insert(QStringLiteral("VAP"), QStringLiteral("1200"));
    catalog.saleTimeByStationCode.insert(QStringLiteral("SHH"), QStringLiteral("1430"));
    dialog.queryAllCacheSaleTimeReply(1, catalog);
    QCOMPARE(table->rowCount(), 2);

    core::RelayTimeList relays;
    const int minutes[] = {0, 59, 60, 61, 120};
    for (int m : minutes) {
        core::RelayTimeEntry e;
        e.fromStationCode = QStringLiteral("VAP");
        e.toStationCode = QStringLiteral("SHH");
        e.relayMinutes = m;
        relays.entries.append(e);
    }
    dialog.queryLcTimeReply(1, relays);
    const QString out = table->item(0, 2) != nullptr ? table->item(0, 2)->text() : QString();
    QVERIFY2(out.contains(QStringLiteral("0分钟")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("59分钟")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("1小时0分钟")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("1小时1分钟")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("2小时0分钟")), qPrintable(out));
    dialog.hide();
}


void TstWidgets::qssLoadsKeySelectorsWithoutParseWarnings()
{
    QFile f(QStringLiteral(":/res/main.qss"));
    QVERIFY2(f.open(QFile::ReadOnly), "控件测试目标必须携带 resources.qrc");
    const QString qss = QString::fromUtf8(f.readAll());
    QVERIFY(!qss.isEmpty());
    for (const QString &selector : {
             QStringLiteral("QPlainTextEdit#logBrowser"),
             QStringLiteral("QPlainTextEdit#logHistoryBrowser"),
             QStringLiteral("QToolButton#moreButton::menu-indicator"),
             QStringLiteral("QToolButton#headerMoreButton::menu-indicator"),
             QStringLiteral("QLabel#flowState[tone=\"error\"]"),
             QStringLiteral("QLabel#flowState[tone=\"success\"]"),
             QStringLiteral("QLabel#flowState[tone=\"busy\"]"),
             QStringLiteral("QLabel#refreshHint"),
             QStringLiteral("QLabel#notificationDeliveryHint"),
             QStringLiteral("QPushButton#cdnApplyButton[dirty=\"true\"]"),
             QStringLiteral("QLabel#statusAccount"),
             QStringLiteral("QLabel#statusCdn"),
             QStringLiteral("QLabel#chartSummary"),
         }) {
        QVERIFY2(qss.contains(selector), qPrintable(QStringLiteral("缺少 QSS 选择器：") + selector));
    }
    QVERIFY(!qss.contains(QStringLiteral("image: none")));
    qApp->setStyleSheet(qss);
}

void TstWidgets::lineChartReverseAxisGridSummaryAndCap()
{
    LineChartView chart;
    QChartView *cv = chart.findChild<QChartView *>();
    QVERIFY(cv != nullptr && cv->chart() != nullptr);
    QList<QAbstractAxis *> hAxes = cv->chart()->axes(Qt::Horizontal);
    QVERIFY(!hAxes.isEmpty());
    auto *hAxis = qobject_cast<QValueAxis *>(hAxes[0]);
    QVERIFY(hAxis != nullptr);
    QVERIFY(!hAxis->isReverse());  // 左 0（最新）→ 右 8（旧），数据与 tooltip 索引不变
    QCOMPARE(hAxis->tickInterval(), 2);
    QVERIFY(!hAxis->isGridLineVisible());

    QList<QAbstractAxis *> vAxes = cv->chart()->axes(Qt::Vertical);
    QVERIFY(!vAxes.isEmpty());
    auto *vAxis = qobject_cast<QValueAxis *>(vAxes[0]);
    QVERIFY(vAxis != nullptr && vAxis->isGridLineVisible());  // Y 浅色水平网格
    QCOMPARE(vAxis->gridLineColor(), QColor(QStringLiteral("#E5E7EB")));

    chart.update(5000);
    // ceil(5000*1.15/20)*20 = 5750，留 15% 余量且不压扁毛刺。
    QVERIFY(vAxis->max() >= 5750);
    QLabel *summary = chart.findChild<QLabel *>(QStringLiteral("chartSummary"));
    QVERIFY(summary != nullptr);
    QVERIFY2(summary->text().contains(QStringLiteral("最新 5000 ms")), qPrintable(summary->text()));
    QVERIFY(summary->text().contains(QStringLiteral("均值 5000 ms")));
    QVERIFY(summary->text().contains(QStringLiteral("最高 5000 ms")));
    QVERIFY(!chart.accessibleDescription().isEmpty());
    QCOMPARE(cv->accessibleDescription(), chart.accessibleDescription());

    // 高频更新：MinimalViewportUpdate + replace 原地替换点集（连续多次更新后点数不超窗口 9 个）。
    QCOMPARE(cv->viewportUpdateMode(), QGraphicsView::MinimalViewportUpdate);
    for (int i = 0; i < 20; ++i) {
        chart.update(100 + i * 37);
    }
    QLineSeries *ls = qobject_cast<QLineSeries *>(cv->chart()->series().value(0));
    QVERIFY(ls != nullptr);
    QCOMPARE(ls->points().size(), 9);
}

void TstWidgets::cdnSettingsPageStatusAndEmptyApplyBlocked()
{
    ConfigData config;
    core::ConfigService settings;
    settings.remove(core::kCdnProxySelectedIp);
    settings.remove(core::kCdnProxyEnabled);
    settings.remove(core::kCdnProxyIpList);
    app::CdnSettingsPage page(settings, &config, nullptr);
    QTabWidget tabs;
    page.build(&tabs);
    QCOMPARE(tabs.tabText(tabs.count() - 1), QStringLiteral("CDN 设置"));
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);
    QLabel *status = root->findChild<QLabel *>(QStringLiteral("cdnTestResult"));
    QLabel *reject = root->findChild<QLabel *>(QStringLiteral("cdnEnableHint"));
    QPushButton *apply = root->findChild<QPushButton *>(QStringLiteral("cdnApplyButton"));
    QVERIFY(status != nullptr && reject != nullptr && apply != nullptr);

    QSignalSpy spy(&page, &app::CdnSettingsPage::cdnConfigChanged);
    apply->click();
    QCOMPARE(spy.count(), 0);  // 无选中节点阻断应用
    QCOMPARE(status->property("state").toString(), QStringLiteral("error"));

    QPushButton *testPb = nullptr;
    for (QPushButton *b : root->findChildren<QPushButton *>()) {
        if (b->text() == QStringLiteral("测试节点")) {
            testPb = b;
            break;
        }
    }
    QVERIFY(testPb != nullptr);
    testPb->click();
    QVERIFY(!testPb->isEnabled());  // 请求期间禁用测试/应用按钮
    QVERIFY(!apply->isEnabled());
    QCOMPARE(testPb->text(), QStringLiteral("测试中…"));
    QCOMPARE(status->property("state").toString(), QStringLiteral("pending"));
    page.showTestResult({QStringLiteral("1.2.3.4")}, {});
    QVERIFY(testPb->isEnabled() && apply->isEnabled());
    QCOMPARE(status->property("state").toString(), QStringLiteral("success"));
}

void TstWidgets::cdnApplyResultRendersRealTerminalState()
{
    // 网络层回传的终态（Disabled/ParseError/ProbeFailed/ProbePassed/
    // Applied/StartFailed）各自如实渲染，失败必须带原因。
    ConfigData config;
    core::ConfigService settings;
    app::CdnSettingsPage page(settings, &config, nullptr);
    QTabWidget tabs;
    page.build(&tabs);
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);
    QLabel *status = root->findChild<QLabel *>(QStringLiteral("cdnTestResult"));
    QVERIFY(status != nullptr);

    const auto apply = [&](net::CdnApplyResult::Status s, const QStringList &addresses,
                           const QString &detail) {
        net::CdnApplyResult result;
        result.status = s;
        result.addresses = addresses;
        result.detail = detail;
        page.showApplyResult(result);
        return qMakePair(status->property("state").toString(), status->text());
    };

    auto out = apply(net::CdnApplyResult::Status::Disabled, {}, QString());
    QCOMPARE(out.first, QStringLiteral("success"));
    QVERIFY2(out.second.contains(QStringLiteral("恢复直连")), qPrintable(out.second));

    out = apply(net::CdnApplyResult::Status::ParseError, {}, QStringLiteral("地址非法"));
    QCOMPARE(out.first, QStringLiteral("error"));
    QVERIFY2(out.second.contains(QStringLiteral("地址非法")), qPrintable(out.second));

    out = apply(net::CdnApplyResult::Status::ProbeFailed, {}, QString());
    QCOMPARE(out.first, QStringLiteral("error"));
    QVERIFY2(out.second.contains(QStringLiteral("没有可用节点")), qPrintable(out.second));

    out = apply(net::CdnApplyResult::Status::ProbePassed,
                { QStringLiteral("1.2.3.4") }, QString());
    QCOMPARE(out.first, QStringLiteral("pending"));
    QVERIFY2(out.second.contains(QStringLiteral("1.2.3.4")), qPrintable(out.second));

    out = apply(net::CdnApplyResult::Status::Applied,
                { QStringLiteral("1.2.3.4") }, QString());
    QCOMPARE(out.first, QStringLiteral("success"));
    QVERIFY2(out.second.contains(QStringLiteral("已生效")), qPrintable(out.second));

    out = apply(net::CdnApplyResult::Status::StartFailed, {},
                QStringLiteral("找不到 CDN 代理子进程"));
    QCOMPARE(out.first, QStringLiteral("error"));
    QVERIFY2(out.second.contains(QStringLiteral("找不到 CDN 代理子进程")),
             qPrintable(out.second));
}

void TstWidgets::cdnSelectionStaysPendingUntilApplied()
{
    // 切换下拉框或自动补入新节点都不得改写「已应用节点」——
    // 否则改端口/切启用/重启会把尚未确认的选择悄悄带上线。
    ConfigData config;
    core::ConfigService settings;
    settings.setValue(core::kCdnProxySelectedIp, QStringLiteral("1.1.1.1"));
    app::CdnSettingsPage page(settings, &config, nullptr);
    QTabWidget tabs;
    page.build(&tabs);
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);
    QComboBox *combo = root->findChild<QComboBox *>(QStringLiteral("cdnNodeCombo"));
    QPushButton *apply = root->findChild<QPushButton *>(QStringLiteral("cdnApplyButton"));
    QVERIFY(combo != nullptr && apply != nullptr);
    QCOMPARE(combo->currentText(), QStringLiteral("1.1.1.1"));

    // DNS 回包补入新节点：不得顶掉已应用节点，也不得改写持久化键。
    page.appendDnsAddresses({ QStringLiteral("2.2.2.2") });
    QCOMPARE(settings.value(core::kCdnProxySelectedIp).toString(), QStringLiteral("1.1.1.1"));
    QCOMPARE(combo->currentText(), QStringLiteral("1.1.1.1"));

    // 手动切换：只改待选状态，持久化键不变，并标记「未应用」。
    const int index = combo->findData(QStringLiteral("2.2.2.2"));
    QVERIFY(index >= 0);
    combo->setCurrentIndex(index);
    QCOMPARE(settings.value(core::kCdnProxySelectedIp).toString(), QStringLiteral("1.1.1.1"));
    QVERIFY(page.hasUnappliedChanges());

    // 点击「应用节点」才落盘已应用节点。
    apply->click();
    QCOMPARE(settings.value(core::kCdnProxySelectedIp).toString(), QStringLiteral("2.2.2.2"));
}

void TstWidgets::cdnLocationDeferredUntilSwitchEnabledWhenStartupOff()
{
    ConfigData config;
    core::ConfigService settings;
    const bool oldEnabled = settings.value(core::kCdnProxyEnabled, false).toBool();
    const QString oldSelected = settings.value(core::kCdnProxySelectedIp).toString();

    // CDN 关闭启动：build() 只把 kCdnProxySelectedIp 恢复成纯 IP 首项，不发位置查询。
    settings.setValue(core::kCdnProxyEnabled, false);
    settings.setValue(core::kCdnProxySelectedIp, QStringLiteral("203.0.113.7"));
    app::CdnSettingsPage page(settings, &config, nullptr);
    QSignalSpy locSpy(&page, &app::CdnSettingsPage::cdnLocationRequested);
    QSignalSpy fromOffSpy(&page, &app::CdnSettingsPage::cdnEnabledFromOff);
    QTabWidget tabs;
    page.build(&tabs);
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);
    QComboBox *combo = root->findChild<QComboBox *>(QStringLiteral("cdnNodeCombo"));
    QCheckBox *enableCb = root->findChild<QCheckBox *>();
    QVERIFY(combo != nullptr && enableCb != nullptr);
    QCOMPARE(locSpy.size(), 0);
    QCOMPARE(combo->count(), 1);
    QCOMPARE(combo->itemText(0), QStringLiteral("203.0.113.7"));

    // 延迟到 CDN 开关从关到开：立即补查恢复首项，并触发原有 DNS 拉取信号。
    enableCb->setChecked(true);
    QVERIFY(enableCb->isChecked());
    QCOMPARE(fromOffSpy.size(), 1);
    QCOMPARE(locSpy.size(), 1);
    QCOMPARE(locSpy.at(0).at(0).toStringList(), QStringList{QStringLiteral("203.0.113.7")});

    // 已带位置文字的条目在再次关闭→开启时不重复请求；关闭本身也不触发位置查询。
    page.updateDnsAddressLocation(QStringLiteral("203.0.113.7"),
                                  QStringLiteral("江苏 - 南京"));
    enableCb->setChecked(false);
    QVERIFY(!enableCb->isChecked());
    QCOMPARE(locSpy.size(), 1);
    enableCb->setChecked(true);
    QVERIFY(enableCb->isChecked());
    QCOMPARE(locSpy.size(), 1);

    settings.setValue(core::kCdnProxyEnabled, oldEnabled);
    settings.setValue(core::kCdnProxySelectedIp, oldSelected);
}

// 位置回包用 IP→索引哈希直达条目，未知 IP 的回包不产生新条目。
void TstWidgets::cdnLocationUpdateHitsComboByIndex()
{
    ConfigData config;
    core::ConfigService settings;
    // 上一个用例可能已把已应用节点写进持久化配置；build() 会把它恢复成首项，
    // 先清空保证条目数从 0 开始计。
    settings.setValue(core::kCdnProxySelectedIp, QString());
    app::CdnSettingsPage page(settings, &config, nullptr);
    QTabWidget tabs;
    page.build(&tabs);
    QWidget *root = tabs.widget(0);
    QVERIFY(root != nullptr);
    QComboBox *combo = root->findChild<QComboBox *>(QStringLiteral("cdnNodeCombo"));
    QVERIFY(combo != nullptr);

    page.appendDnsAddresses({ QStringLiteral("10.0.0.5"),
                              QStringLiteral("10.0.0.6") });
    QCOMPARE(combo->count(), 2);

    // 位置回包只更新对应条目：文本按「IP - 位置」渲染。
    page.updateDnsAddressLocation(QStringLiteral("10.0.0.5"),
                                  QStringLiteral("江苏 - 南京 · 电信"));
    const int idx = combo->findData(QStringLiteral("10.0.0.5"));
    QVERIFY(idx >= 0);
    QCOMPARE(combo->itemText(idx),
             QStringLiteral("10.0.0.5 - 江苏 - 南京 · 电信"));
    // 相邻条目不受影响。
    QCOMPARE(combo->itemText(combo->findData(QStringLiteral("10.0.0.6"))),
             QStringLiteral("10.0.0.6"));

    // 未知 IP 的回包不产生新条目、不改任何现有文本。
    const QString before = combo->itemText(idx);
    page.updateDnsAddressLocation(QStringLiteral("99.99.99.99"),
                                  QStringLiteral("不存在的节点"));
    QCOMPARE(combo->itemText(idx), before);
    QCOMPARE(combo->findData(QStringLiteral("99.99.99.99")), -1);
}

void TstWidgets::dpiClampPixelsAndAccessibleAlert()
{
    QCOMPARE(app::dpiClampPixelSize(32, 1.0), 32);
    QCOMPARE(app::dpiClampPixelSize(32, 1.5), 48);
    QCOMPARE(app::dpiClampPixelSize(32, 2.0), 64);
    QCOMPARE(app::dpiClampPixelSize(32, 0.0), 32);
    QCOMPARE(app::dpiClampPixelSize(0, 2.0), 2);

    QLabel label;
    label.setAccessibleName(QStringLiteral("自动刷新状态"));
    label.setAccessibleDescription(QStringLiteral("已关闭"));
    QCOMPARE(label.accessibleName(), QStringLiteral("自动刷新状态"));
    if (QAccessible::isActive()) {
        QAccessibleEvent event(&label, QAccessible::Alert);
        QAccessible::updateAccessibility(&event);
    }
}

void TstWidgets::darkThemeResourceAndApplySwitch()
{
    // 暗色 QSS 变体随包分发且包含关键选择器。
    QFile f(QStringLiteral(":/res/main-dark.qss"));
    QVERIFY2(f.open(QFile::ReadOnly), "resources.qrc 必须携带 qss/main-dark.qss");
    const QString darkQss = QString::fromUtf8(f.readAll());
    QVERIFY(!darkQss.isEmpty());
    for (const QString &selector : {
             QStringLiteral("QLineEdit {"),
             QStringLiteral("QMenu {"),
             QStringLiteral("QCheckBox, QRadioButton {"),
             QStringLiteral("QTableView {"),
             QStringLiteral("QDialog {"),
             QStringLiteral("QDockWidget#logDock::title"),
         }) {
        QVERIFY2(darkQss.contains(selector), qPrintable(QStringLiteral("暗色 QSS 缺少：") + selector));
    }

    using app::theme::Mode;
    QCOMPARE(app::theme::settingFromMode(Mode::Dark), QStringLiteral("dark"));
    QCOMPARE(app::theme::settingFromMode(Mode::Light), QStringLiteral("light"));
    QCOMPARE(app::theme::settingFromMode(Mode::System), QStringLiteral("system"));
    QCOMPARE(app::theme::modeFromSetting(QStringLiteral("DARK")), Mode::Dark);
    QCOMPARE(app::theme::modeFromSetting(QStringLiteral(" System ")), Mode::System);
    QCOMPARE(app::theme::modeFromSetting(QStringLiteral("unknown")), Mode::Light);
    QVERIFY(!app::theme::isDarkMode(Mode::Light));
    QVERIFY(app::theme::isDarkMode(Mode::Dark));
    // C++ 端颜色统一从角色表取，浅/深两套值与 QSS 令牌同源。
    using app::theme::ColorRole;
    QCOMPARE(app::theme::color(ColorRole::Base, false), QColor(QStringLiteral("#FFFFFF")));
    QCOMPARE(app::theme::color(ColorRole::Base, true), QColor(QStringLiteral("#1F2933")));
    QCOMPARE(app::theme::color(ColorRole::LogError, true), QColor(QStringLiteral("#F28B82")));
    QCOMPARE(app::theme::color(ColorRole::ActionFocusRing, true),
             QColor(QStringLiteral("#F5C15C")));

    // 切换到暗色：调色板与 currentDark 状态翻转并发通知；随后恢复浅色，
    // 避免影响后续/全局样式（main() 里的 QSS 警告哨兵也在盯着暗色变体）。
    // 先创建图表再切暗色：验证 darkChanged 信号能即时把内层 QChartView 背景从白底
    // 刷成与容器一致的暗色 #1F2933，切回浅色恢复 #FFFFFF，轴文字与网格同步可读。
    LineChartView lineChart;
    BarChartView barChart;
    QChartView *lineView = lineChart.findChild<QChartView *>();
    QChartView *barView = barChart.findChild<QChartView *>();
    QVERIFY(lineView != nullptr && barView != nullptr);
    QCOMPARE(lineView->chart()->backgroundBrush().color(), QColor(QStringLiteral("#FFFFFF")));
    QCOMPARE(barView->chart()->backgroundBrush().color(), QColor(QStringLiteral("#FFFFFF")));

    QSignalSpy darkSpy(&app::theme::Notifier::instance(), &app::theme::Notifier::darkChanged);
    app::theme::applyTheme(*qApp, Mode::Dark, nullptr);
    QVERIFY(app::theme::currentDark());
    QCOMPARE(darkSpy.count(), 1);
    QCOMPARE(darkSpy.constFirst().value(0).toBool(), true);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#171D26")));
    QCOMPARE(lineView->chart()->backgroundBrush().color(), QColor(QStringLiteral("#1F2933")));
    QCOMPARE(barView->chart()->backgroundBrush().color(), QColor(QStringLiteral("#1F2933")));
    QCOMPARE(lineView->backgroundBrush().color(), QColor(QStringLiteral("#1F2933")));
    QCOMPARE(barView->backgroundBrush().color(), QColor(QStringLiteral("#1F2933")));
    const QList<QAbstractAxis *> barAxes = barView->chart()->axes(Qt::Horizontal)
                                            + barView->chart()->axes(Qt::Vertical);
    for (QAbstractAxis *axis : barAxes) {
        QCOMPARE(axis->labelsColor(), QColor(QStringLiteral("#C9D6E4")));
    }
    QCOMPARE(barView->chart()->legend()->labelColor(), QColor(QStringLiteral("#C9D6E4")));
    app::theme::applyTheme(*qApp, Mode::Light, nullptr);
    QCOMPARE(lineView->chart()->backgroundBrush().color(), QColor(QStringLiteral("#FFFFFF")));
    QCOMPARE(barView->chart()->backgroundBrush().color(), QColor(QStringLiteral("#FFFFFF")));
    QVERIFY(!app::theme::currentDark());
    QCOMPARE(darkSpy.count(), 2);
    QCOMPARE(darkSpy.constLast().value(0).toBool(), false);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#F7F9FC")));
    QFile light(QStringLiteral(":/res/main.qss"));
    QVERIFY(light.open(QFile::ReadOnly));
    qApp->setStyleSheet(QString::fromUtf8(light.readAll()));
}

void TstWidgets::musicControllerStaysSilentUntilPlaybackRequested()
{
    ConfigData config;
    config.generalSetting.customMusic = true;
    config.generalSetting.customMusicPath =
        QDir(QDir::tempPath()).filePath(QStringLiteral("yunying-no-such-music.mp3"));
    app::MusicController music(&config);
    QMediaPlayer *player = music.findChild<QMediaPlayer *>();
    QVERIFY(player != nullptr);
    QCOMPARE(player->source(), QUrl());

    QSignalSpy failed(&music, &app::MusicController::playbackFailed);
    QTest::qWait(100);
    QCOMPARE(failed.count(), 0);
    QVERIFY(!music.isPlaying());

    // 用户真正请求播放时，文件缺失仍必须给出失败事实。
    music.toggle();
    QCOMPARE(failed.count(), 1);
    QVERIFY(!music.isPlaying());
    QVERIFY(player->source().isEmpty());
}

int main(int argc, char *argv[])
{
    // CI 没有显示服务器：控件测试固定用 offscreen 平台插件。
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    }
    QApplication app(argc, argv);
    // QSettings 用测试专用的组织/应用名，避免读写用户真实配置。
    QCoreApplication::setOrganizationName(QStringLiteral("12306-yunying-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_widgets"));

    // 控件测试真正加载 app 的 QSS 资源，并捕获解析警告。
    g_qssWarnings.clear();
    QtMessageHandler previousHandler = qInstallMessageHandler(qssWarningHandler);
    QFile qssFile(QStringLiteral(":/res/main.qss"));
    if (qssFile.open(QFile::ReadOnly)) {
        app.setStyleSheet(QString::fromUtf8(qssFile.readAll()));
    }
    qInstallMessageHandler(previousHandler);

    TstWidgets testCase;
    const int result = QTest::qExec(&testCase, argc, argv);
    if (!g_qssWarnings.isEmpty()) {
        for (const QString &w : g_qssWarnings) {
            qWarning("QSS 解析警告: %s", qPrintable(w));
        }
        return 1;
    }
    return result;
}

#include "tst_widgets.moc"
