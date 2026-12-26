#include <QtTest>

#include <QApplication>
#include <QAction>
#include <QDockWidget>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QPushButton>
#include <QScreen>
#include <QWidget>

#include "app/shell/mainwindow.h"
#include "app/shell/mainwindow_parts.h"
#include "app/views/widgets/querypanel.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/log/log_bus.h"
#include "core/payflow/payflow.h"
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
    void queryNoCompleteOrder() override {}
    void cqueryQueue() override {}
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
} // namespace

class ShellSmokeTest : public QObject
{
    Q_OBJECT

private slots:
    void constructRestoresClampedGeometryAndShellContracts();
    void toastPositionsAtHostBottomCenterOnFirstShowAndQueue();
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
