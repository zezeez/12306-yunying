#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QTimeEdit>
#include <QSignalSpy>
#include <QStringList>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtTest>

#include "app/state/selectionmodel.h"
#include "app/views/dialogs/logindialog.h"
#include "app/views/dialogs/passengerdialog.h"
#include "app/views/dialogs/selltimequerydialog.h"
#include "app/views/dialogs/seattypedialog.h"
#include "app/views/dialogs/trainnodialog.h"
#include "app/views/dialogs/settings/cdnsettingspage.h"
#include "app/views/dialogs/settings/grabsettingspage.h"
#include "app/views/dialogs/settings/paysettingspage.h"
#include "app/views/widgets/customlabel.h"
#include "app/views/widgets/doublelistwidget.h"
#include "app/views/widgets/querypanel.h"
#include "app/views/widgets/selectionpanel.h"
#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/domain/passenger.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_description.h"
#include "core/log/log_bus.h"
#include "core/protocol/saletime.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/transport/networkexecutor.h"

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
    quint64 lastScNameGeneration = 0;
    quint64 lastCatalogGeneration = 0;
    quint64 lastLcTimeGeneration = 0;
    QString lastLcTimeCode;

    void leftTicketInit() override {}
    void queryTicket(const core::analysis::AnalysisRequest &) override {}
    bool tryBeginTicketQuery() override { return false; }
    void cancelTicketQuery() override {}
    bool isTicketQueryInFlight() const override { return false; }
    void queryTrainStopStation(const QList<QString> &, QUERYTYPE) override {}
    void getPassengerInfo() override {}
    void installStationDirectory(const StationDirectory &) override {}
    QString stationCode(const QString &) const override { return {}; }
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
    void restartMidStationQuery(const QList<core::TrainIdentifyKey> &,
                                const QMap<QString, QString> &,
                                const QList<QString> &, int) override {}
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
    // E14：两个曾经触发堆损坏的控件必须能构造/析构并挂进布局树。
    void multiAreaLabelConstructsAndOwnsLayout();
    void paySettingsPageBuildsIntoLayout();
    // M-11/M-12/M-13 与第 11 条：CDN 设置页终态反馈、关闭态可测试与选中语义。
    void cdnSettingsPageStateAndTerminalFeedback();
    // D1/D2/D3：查询面板状态一致性。
    void autoRefreshRestorePublishesFactEvenWhileBlocked();
    void showPriceToggledSignalFollowsMenuAction();
    void clearingStationInputClearsBoundCode();
    // 乘车人条目按 Passenger::operator==（姓名+证件号+票种）判身份：
    // 同名不同证件、或同名同证件不同票种，都是两个人，搬移时不得互吞。
    void passengerItemsKeyedByIdentityNotName();
    // 对话框的 syncSelection 必须把 Passenger 写进选择模型：同名不同票种
    // 是两个人，顺序变化也要写回（提交按选中顺序）。
    void passengerSyncWritesPassengersToModel();
    // N63：抢票冻结期所有用户搬移入口（含双击汇入的 moveCurrent/*All）必须
    // 成为 no-op；setContent 是纯渲染，冻结期仍可刷新，不被冻结误伤。
    void frozenDoubleListRejectsAllMutations();
    // H1：定时抢票载入时规范化哨兵日期/旧时间，并让子控件启用态与各自开关一致。
    void grabSettingsPageNormalizesLegacyDateAndEnabledStates();
    // H4：已选席别上移/下移必须写回选择模型与持久化配置。
    void seatTypeOrderChangeWritesModelAndConfig();
    // H8：时间段优先设置不得被初始值覆盖，且仅在规则激活时可编辑。
    void trainNoDialogRestoresTimeWindowWithoutReset();
    // H1/H3：抢票开始 → 轮询 → 停止后，主查询按钮恢复 enabled 与“查询”文案。
    void grabPollingClearedWhenGrabStops();
    // H2：短信倒计时中返回密码登录，再进入验证码阶段时按钮不得停在旧数字且永久禁用。
    void smsBackDuringCountdownRestoresButtonOnReentry();
    // H2：reset() 同样要停掉倒计时并清掉残留的短信输入与错误提示。
    void smsResetClearsCountdownAndStaleFields();
    // M16：自动刷新跳过站名编辑，且按已提交条件查询、不提交草稿。
    void autoRefreshSkipsStationEditingAndKeepsCommittedCondition();
    // M23：起售时间查询代次保护，迟到回包/失败不改写新一轮，站码快照冻结。
    void saleTimeQueryGenerationGuardsLateReplies();
    // M24：扫码面板四态、刷新入口与忙碌中禁止切页签。
    void qrPanelFourStatesAndBusyTabSwitch();
    // M32：手动提交校验失败聚焦出错框 + 发 Toast；被动编辑标红不抢焦点。
    void validationSubmitFocusesFieldWithoutStealingOnEdit();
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
}

void TstWidgets::cdnSettingsPageStateAndTerminalFeedback()
{
    ConfigData config;
    core::ConfigService service;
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
    // 布局添加顺序：hint → m_summary → m_testResult，三者共用 settingsHint 样式名。
    const QList<QLabel *> hints = root->findChildren<QLabel *>(QStringLiteral("settingsHint"));
    QVERIFY(hints.size() >= 3);
    QLabel *result = hints.at(2);

    // M-13：默认关闭态仍可编辑、测试；按钮可用，不会出现「输入全禁用但按钮可点」的死路。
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

    // M-11/M-12：空结果与全部重复都必须写终态，不能停在「正在获取…」。
    page.appendDnsAddresses(QStringList());
    QVERIFY(result->text().contains(QStringLiteral("未获取到节点")));
    page.appendDnsAddresses({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") });
    QVERIFY(result->text().contains(QStringLiteral("新增 2 个")));
    QCOMPARE(service.value(core::kCdnProxySelectedIp).toString(), QStringLiteral("1.2.3.4"));
    QCOMPARE(changed.size(), 0);
    page.appendDnsAddresses({ QStringLiteral("1.2.3.4") });
    QVERIFY(result->text().contains(QStringLiteral("均已在列表中")));

    // 第 11 条：新解析结果自动选中首条新节点并同步 selected_ip，但不自动应用。
    page.appendDnsAddresses({ QStringLiteral("9.9.9.9") });
    QCOMPARE(service.value(core::kCdnProxySelectedIp).toString(), QStringLiteral("9.9.9.9"));
    QCOMPARE(ipCombo->currentData().toString(), QStringLiteral("9.9.9.9"));
    QCOMPARE(changed.size(), 0);
    // 下拉切换同样只改选中项，生效统一由「应用节点」触发。
    ipCombo->setCurrentIndex(0);
    QCOMPARE(service.value(core::kCdnProxySelectedIp).toString(), QStringLiteral("1.2.3.4"));
    QCOMPARE(changed.size(), 0);
    applyPb->click();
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
    // 先建 AppConfig 单例，setStationCodes 才有活模型可改（D3 断言需要）。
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
    // 否则 queryTicket 会按旧 staFromCode 发查询（D3）。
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
    // 展示串视图仍与以前一致，摘要/抢票提示不用改。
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
        } else if (cb->text() == QStringLiteral("接受增开列车")) {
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

    // 停止抢票：按钮必须恢复“查询”且可点（H1/H3）。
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

    // 点击获取验证码，收到状态机接受事实后才启动倒计时（B4 接线）。
    dialog.smsRefreshLimit();
    emit login.smsRequestAccepted();
    QCoreApplication::processEvents();
    QCOMPARE(dialog.smsPb->text(), QStringLiteral("60"));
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
    FakeQueryServiceForWidgetsTest query;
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
    QCOMPARE(dialog.tipsLabel->text(), QStringLiteral("加载中..."));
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

    TstWidgets testCase;
    return QTest::qExec(&testCase, argc, argv);
}

#include "tst_widgets.moc"
