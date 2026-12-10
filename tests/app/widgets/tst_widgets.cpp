#include <QApplication>
#include <QSignalSpy>
#include <QStringList>
#include <QtTest>

#include "app/state/selectionmodel.h"
#include "app/views/dialogs/trainnodialog.h"
#include "app/views/widgets/doublelistwidget.h"
#include "app/views/widgets/selectionpanel.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/domain/train_description.h"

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
    // 用户排好的顺序要写回模型——抢票提交用的就是 trainList() 的顺序。
    void reorderWritesThroughToModel();
    // 外部灌入新车次触发按快照重绘时，要保留用户排好的顺序，不能被旧模型顺序改回去。
    void externalModelChangeKeepsUserOrder();
    // refreshList 只比较展示文本：文本相同的行原样保留（连键都不重设），
    // 文本变化时才 setText/setData（键随文本一起重写）；新行一定会被初始化。
    void setContentOnlyRewritesRowsWithChangedText();
    // 选座/铺摘要：未选显示"未选择（可选 N）"且 N 随人数变化，已选显示 x/N。
    void seatTipsTextUnselectedAndTotalFollowsPassengers();
};

void TstWidgets::reorderEmitsOrderChangedOnlyWhenMoved()
{
    DoubleListWidget list;
    list.setContent(QList<QPair<QString, core::TrainIdentifyKey> >(),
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
    QCOMPARE(trainCodes(list.rightListKeys()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));

    // 下移同理；到底部后不再广播。
    list.setRightCurrentRow(1);
    list.moveRightItemDown();
    QCOMPARE(orderSpy.count(), 2);
    QCOMPARE(trainCodes(list.rightListKeys()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G3"), QStringLiteral("G1")}));
    // 当前项现在已在底部，再下移不改变顺序。
    list.moveRightItemDown();
    QCOMPARE(orderSpy.count(), 2);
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
    QCOMPARE(trainCodes(list->rightListKeys()),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2"), QStringLiteral("G3")}));

    // 把 G2 上移到第一位。listOrderChanged → syncSelection 写回模型。
    list->setRightCurrentRow(1);
    list->moveRightItemUp();

    QCOMPARE(trainCodes(model.trainList()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));
    QCOMPARE(trainCodes(list->rightListKeys()), trainCodes(model.trainList()));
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
    QCOMPARE(trainCodes(list->rightListKeys()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));
    QCOMPARE(trainCodes(model.trainList()),
             QStringList({QStringLiteral("G2"), QStringLiteral("G1"), QStringLiteral("G3")}));
    QCOMPARE(changes.count(), 1);
}

void TstWidgets::setContentOnlyRewritesRowsWithChangedText()
{
    DoubleListWidget list;
    const QList<QPair<QString, core::TrainIdentifyKey> > empty;

    // 首灌：新 item 文本为空，必须写入文本与键。
    list.setContent(empty, contentOf({QStringLiteral("G1"), QStringLiteral("G2")}));
    QCOMPARE(list.rightListContent(),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));
    QCOMPARE(trainCodes(list.rightListKeys()),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));

    // 文本相同、键不同：只认文本，跳过整行——新键不写入，旧键保留。
    QList<QPair<QString, core::TrainIdentifyKey> > sameTextNewKeys;
    sameTextNewKeys.append(qMakePair(QStringLiteral("G1"),
                                     core::trainLabel(QStringLiteral("G8"), kFrom, kTo)));
    sameTextNewKeys.append(qMakePair(QStringLiteral("G2"),
                                     core::trainLabel(QStringLiteral("G7"), kFrom, kTo)));
    list.setContent(empty, sameTextNewKeys);
    QCOMPARE(list.rightListContent(),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));
    QCOMPARE(trainCodes(list.rightListKeys()),
             QStringList({QStringLiteral("G1"), QStringLiteral("G2")}));

    // 文本变化的行：文本与键一起重写；文本相同的行保持原样。
    QList<QPair<QString, core::TrainIdentifyKey> > oneTextChanged;
    oneTextChanged.append(qMakePair(QStringLiteral("G9"),
                                    core::trainLabel(QStringLiteral("G9"), kFrom, kTo)));
    oneTextChanged.append(qMakePair(QStringLiteral("G2"),
                                    core::trainLabel(QStringLiteral("G7"), kFrom, kTo)));
    list.setContent(empty, oneTextChanged);
    QCOMPARE(list.rightListContent(),
             QStringList({QStringLiteral("G9"), QStringLiteral("G2")}));
    QCOMPARE(trainCodes(list.rightListKeys()),
             QStringList({QStringLiteral("G9"), QStringLiteral("G2")}));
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
