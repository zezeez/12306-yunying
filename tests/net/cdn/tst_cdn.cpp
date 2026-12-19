#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QNetworkProxy>
#include <QNetworkProxyQuery>
#include <QPointer>
#include <QProcess>
#include <QSslSocket>
#include <QTimer>

#include "net/cdn/cdnprobe.h"
#include "net/cdn/cdnproxy.h"

namespace {

// 假 QProcess：不真正拉起可执行文件，测试按需发 started/errorOccurred/finished。
// 这样"启动失败"和"started 永不到达"都能确定性地复现，不必真的挂一个进程。
// started 带 QPrivateSignal，派生类不能 emit，统一走元对象按名字调用信号。
class FakeProcess : public QProcess
{
public:
    using QProcess::QProcess;

    void fireStarted()
    {
        QMetaObject::invokeMethod(this, "started", Qt::QueuedConnection);
    }
    void fireFailed(ProcessError error)
    {
        QMetaObject::invokeMethod(this, "errorOccurred", Qt::QueuedConnection,
                                  Q_ARG(QProcess::ProcessError, error));
    }
    void fireFinished(int code = 0, ExitStatus status = NormalExit)
    {
        QMetaObject::invokeMethod(this, "finished", Qt::QueuedConnection,
                                  Q_ARG(int, code),
                                  Q_ARG(QProcess::ExitStatus, status));
    }
    // R2-P1-07：触发 stdout 就绪可读。内容由 Controller 的 StdoutReader 注入点
    // 提供（假进程无法向 QProcess 内部缓冲写数据）。
    void fireReadyRead()
    {
        QMetaObject::invokeMethod(this, "readyReadStandardOutput", Qt::QueuedConnection);
    }
};

// 测试用 stdout reader：返回本轮端口的 READY 握手文本。
QByteArray readyTextFor(QProcess *, quint16 port)
{
    return QByteArray(net::cdn::kReadyToken) + ' ' + QByteArray::number(port) + '\n';
}

template <typename Predicate>
bool waitFor(Predicate predicate, int waitMs = 2000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < waitMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return predicate();
}

} // namespace

class CdnTest : public QObject
{
    Q_OBJECT

private slots:
    void parsesOneIpPerLine();
    void rejectsBadAddresses();
    void emptyListDisablesCdn();
    void factoryTargetsOnly12306();
    void probeKeepsOnlyAvailable();
    void probeTimeoutDropsAddress();
    void cancelIgnoresLateResult();
    void newRunInvalidatesPrevious();
    void lateCallbackAfterDestroyIsSafe();

    // 评审 13：最严重的几处风险此前只靠门禁，没有运行时用例。
    void destroyWithInFlightSocketIsSafe();
    // A3：连续 20 次「发起探测后立即销毁」无 UAF/无迟到回调。
    void destroyImmediatelyAfterStartStress();
    void controllerFailedToStartIsReported();
    void fakeProcessNeverSignalsStartedTimesOut();
    void lateFinishedFromOldGenerationIsIgnored();
    // H2/M1：连续 apply 后旧进程对象必须被回收，不能每次切换都留下 QProcess。
    void oldProcessIsReclaimedAfterRestart();
};

void CdnTest::parsesOneIpPerLine()
{
    QString error;
    const net::cdn::Config config = net::cdn::parseConfig(
        QStringLiteral(" 1.2.3.4 \n\n# comment\n2001:db8::1\n1.2.3.4 # duplicate\n"),
        true, 9123, &error);

    QVERIFY(error.isEmpty());
    QVERIFY(config.enabled);
    QCOMPARE(config.port, quint16(9123));
    QCOMPARE(config.addresses, QStringList({ QStringLiteral("1.2.3.4"),
                                              QStringLiteral("2001:db8::1") }));
}

void CdnTest::rejectsBadAddresses()
{
    QString error;
    const net::cdn::Config bad = net::cdn::parseConfig(
        QStringLiteral("1.2.3.4\n999.1.1.1"), true, 8899, &error);
    QVERIFY(!error.isEmpty());
    QVERIFY(!bad.enabled);

    error.clear();
    const net::cdn::Config loopback = net::cdn::parseConfig(
        QStringLiteral("127.0.0.1"), true, 8899, &error);
    QVERIFY(!error.isEmpty());
    QVERIFY(!loopback.enabled);

    error.clear();
    const net::cdn::Config port = net::cdn::parseConfig(
        QStringLiteral("1.2.3.4"), true, 70000, &error);
    QVERIFY(!error.isEmpty());
    QCOMPARE(port.port, net::cdn::kDefaultProxyPort);
}

void CdnTest::emptyListDisablesCdn()
{
    QString error;
    const net::cdn::Config config = net::cdn::parseConfig(
        QStringLiteral("\n# only comments\n"), true, 8899, &error);
    QVERIFY(!error.isEmpty());
    QVERIFY(!config.enabled);
    QVERIFY(config.addresses.isEmpty());
}

void CdnTest::factoryTargetsOnly12306()
{
    net::cdn::Runtime runtime;
    net::cdn::ProxyFactory factory(&runtime);

    const QNetworkProxyQuery target(QStringLiteral("kyfw.12306.cn"), 443,
                                    QStringLiteral("https"));
    QCOMPARE(factory.queryProxy(target).first().type(), QNetworkProxy::NoProxy);

    runtime.setState(true, 9123);
    const QList<QNetworkProxy> proxies = factory.queryProxy(target);
    QCOMPARE(proxies.size(), 1);
    QCOMPARE(proxies.first().type(), QNetworkProxy::HttpProxy);
    QCOMPARE(proxies.first().hostName(), QStringLiteral("127.0.0.1"));
    QCOMPARE(proxies.first().port(), quint16(9123));

    const QNetworkProxyQuery other(QStringLiteral("example.com"), 443,
                                   QStringLiteral("https"));
    QCOMPARE(factory.queryProxy(other).first().type(), QNetworkProxy::NoProxy);

    runtime.setState(false, 9123);
    QCOMPARE(factory.queryProxy(target).first().type(), QNetworkProxy::NoProxy);
}

void CdnTest::probeKeepsOnlyAvailable()
{
    // 注入确定性探测：只有第二个节点通过，结果必须按输入顺序只保留它。
    net::cdn::Prober::Probe probe = [](const QString &address, int,
                                       const std::function<void(bool)> &done) {
        QTimer::singleShot(0, [address, done]() { done(address == QStringLiteral("2.2.2.2")); });
    };
    net::cdn::Prober prober(nullptr, probe, 50);

    QStringList result;
    bool delivered = false;
    QEventLoop loop;
    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    prober.start({ QStringLiteral("1.1.1.1"), QStringLiteral("2.2.2.2"),
                   QStringLiteral("3.3.3.3") },
                 [&](const QStringList &available) {
                     result = available;
                     delivered = true;
                     loop.quit();
                 });
    loop.exec();

    QVERIFY(delivered);
    QCOMPARE(result, QStringList({ QStringLiteral("2.2.2.2") }));
}

void CdnTest::probeTimeoutDropsAddress()
{
    // 走真实 TLS 探测路径：保留地址不可达，短超时后必须返回空列表。
    net::cdn::Prober prober(nullptr, {}, 150);

    QStringList result;
    bool delivered = false;
    QEventLoop loop;
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);
    prober.start({ QStringLiteral("203.0.113.1") }, [&](const QStringList &available) {
        result = available;
        delivered = true;
        loop.quit();
    });
    loop.exec();

    QVERIFY(delivered);
    QVERIFY(result.isEmpty());
}

void CdnTest::cancelIgnoresLateResult()
{
    QList<std::function<void(bool)>> pending;
    net::cdn::Prober::Probe probe = [&](const QString &, int,
                                        const std::function<void(bool)> &done) {
        pending.append(done);
    };
    net::cdn::Prober prober(nullptr, probe, 50);

    bool delivered = false;
    prober.start({ QStringLiteral("1.1.1.1") }, [&](const QStringList &) { delivered = true; });
    prober.cancel();
    QCOMPARE(pending.size(), 1);
    pending.first()(true);
    QTest::qWait(50);
    QVERIFY(!delivered);
}

void CdnTest::newRunInvalidatesPrevious()
{
    QList<std::function<void(bool)>> pending;
    net::cdn::Prober::Probe probe = [&](const QString &address, int,
                                        const std::function<void(bool)> &done) {
        if (address == QStringLiteral("1.1.1.1")) {
            pending.append(done);
        } else {
            done(true);
        }
    };
    net::cdn::Prober prober(nullptr, probe, 50);

    QStringList result;
    QEventLoop loop;
    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    prober.start({ QStringLiteral("1.1.1.1") }, [&](const QStringList &available) {
        result = available;
    });
    prober.start({ QStringLiteral("2.2.2.2") }, [&](const QStringList &available) {
        result = available;
        loop.quit();
    });
    loop.exec();
    QCOMPARE(result, QStringList({ QStringLiteral("2.2.2.2") }));

    // 上一轮的迟到结果不得再触发任何回调或覆盖新一轮的结论。
    QCOMPARE(pending.size(), 1);
    pending.first()(true);
    QTest::qWait(50);
    QCOMPARE(result, QStringList({ QStringLiteral("2.2.2.2") }));
}

void CdnTest::lateCallbackAfterDestroyIsSafe()
{
    // 回归 A4 深层 UAF：注入 probe 把 done 存到外部，Prober 析构后再调用。
    // 修复前 doneOne 捕获裸 this，此时会解引用已释放对象；修复后用 QPointer 判空直接返回。
    QList<std::function<void(bool)>> pending;
    net::cdn::Prober::Probe probe = [&](const QString &, int,
                                        const std::function<void(bool)> &done) {
        pending.append(done);
    };

    bool delivered = false;
    {
        net::cdn::Prober prober(nullptr, probe, 50);
        prober.start({ QStringLiteral("1.1.1.1") },
                     [&](const QStringList &) { delivered = true; });
        QCOMPARE(pending.size(), 1);
    } // prober 在此析构；在途 done 仍在 pending 里。

    // 析构后触发迟到回调：不得崩溃，也不得调用已销毁对象的 done。
    pending.first()(true);
    QTest::qWait(50);
    QVERIFY(!delivered);
}

void CdnTest::destroyWithInFlightSocketIsSafe()
{
    // 评审 13：真实 TLS 路径下 socket 在途时销毁 Prober。修复前 socket 无父对象、
    // cancel 不撤销在途连接；修复后析构走 abortInFlight()，迟到事件不再解引用已释放对象。
    // 用不可达地址 + 较长超时，保证销毁时 socket 确实还在 flight 中。
    QPointer<QSslSocket> socket;
    bool delivered = false;
    {
        net::cdn::Prober prober(nullptr, {}, 5000);
        prober.start({ QStringLiteral("203.0.113.1") },
                     [&](const QStringList &) { delivered = true; });
        const QList<QSslSocket *> live = prober.findChildren<QSslSocket *>();
        QVERIFY2(!live.isEmpty(), "真实 TLS 路径应创建在途 QSslSocket");
        socket = live.first();
    } // 析构时 socket 仍在途

    // 析构后驱动事件循环：socket 已被 disconnect + abort，迟到事件不得触发 done。
    QTest::qWait(100);
    QVERIFY(!delivered);
    // socket 以 Prober 为父且经 deleteLater 回收（若 deleteLater 尚未处理也不悬空）。
    if (socket) {
        QVERIFY(socket->state() == QAbstractSocket::UnconnectedState);
    }
}

void CdnTest::destroyImmediatelyAfterStartStress()
{
    // A3：网络线程 done 可能在 GUI 侧控制器销毁后才到达。用注入 probe 保存
    // done，重复 20 次「start → 立即析构 → 触发迟到 done」，QPointer 双重判空
    // 必须每次都拒绝派发（否则 UAF/重复 finish）。
    for (int i = 0; i < 20; ++i) {
        QList<std::function<void(bool)>> pending;
        net::cdn::Prober::Probe probe = [&](const QString &, int,
                                            const std::function<void(bool)> &done) {
            pending.append(done);
        };
        int deliveries = 0;
        {
            net::cdn::Prober prober(nullptr, probe, 50);
            prober.start({QStringLiteral("1.1.1.1")},
                         [&](const QStringList &) { ++deliveries; });
        }
        for (auto &done : pending) {
            done(true);
        }
        QCOMPARE(deliveries, 0);
    }
}

void CdnTest::controllerFailedToStartIsReported()
{
    // 评审 13：子进程启动失败（FailedToStart）必须上报 lastError、回落 runtime，
    // 且不能依赖 finished 到来（失败时它可能永不到达）。
    net::cdn::Runtime runtime;
    runtime.setState(true, 9123);
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    FakeProcess *fake = nullptr;
    controller.setProcessFactory([&](QObject *parent) {
        fake = new FakeProcess(parent);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireFailed(QProcess::FailedToStart);
    });

    net::cdn::Config config;
    config.enabled = true;
    config.port = 9123;
    config.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(config);

    QVERIFY(waitFor([&]() { return !controller.lastError().isEmpty(); }));
    QVERIFY(!runtime.enabled());
    QVERIFY(!controller.isRunning());
    QVERIFY(fake != nullptr);
    // errorOccurred 分支显式回收，m_process 归空，后续 stop 不应重复 terminate。
    controller.stop();
    QVERIFY(!controller.isRunning());
}

void CdnTest::fakeProcessNeverSignalsStartedTimesOut()
{
    // 评审 13：假 QProcess 既不 started 也不 error——启动超时兜底必须生效，
    // 且全程不阻塞网络线程（apply() 同步返回，后续由定时器事件驱动）。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    controller.setProcessFactory([](QObject *parent) {
        return static_cast<QProcess *>(new FakeProcess(parent));
    });
    //  starter 故意什么都不做：never emits started / errorOccurred。
    controller.setProcessStarter([](QProcess *, const QString &, const QStringList &) {});
    controller.setStartTimeoutMs(30);

    net::cdn::Config config;
    config.enabled = true;
    config.port = 9123;
    config.addresses = { QStringLiteral("1.2.3.4") };

    QElapsedTimer elapsed;
    elapsed.start();
    controller.apply(config);
    QVERIFY2(elapsed.elapsed() < 500, "apply() 必须事件驱动返回，不得 waitForStarted 阻塞");
    QVERIFY(!runtime.enabled()); // started 未到，runtime 不能提前置 true

    QVERIFY(waitFor([&]() { return controller.lastError().contains(QStringLiteral("启动超时")); }));
    QVERIFY(!runtime.enabled());
}

void CdnTest::lateFinishedFromOldGenerationIsIgnored()
{
    // 评审 13：一次 apply 重启代理时，旧进程迟到的 finished 不得改写新代理的 runtime。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    QList<FakeProcess *> started;
    controller.setProcessFactory([&](QObject *parent) {
        auto *fake = new FakeProcess(parent);
        started.append(fake);
        return static_cast<QProcess *>(fake);
    });
    controller.setStdoutReader(readyTextFor);
    controller.setProcessStarter([&](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
        static_cast<FakeProcess *>(process)->fireReadyRead();
    });

    net::cdn::Config first;
    first.enabled = true;
    first.port = 9123;
    first.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(first);
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9123; }));
    QCOMPARE(started.size(), 1);

    net::cdn::Config second = first;
    second.port = 9222;
    controller.apply(second);
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9222; }));
    QCOMPARE(started.size(), 2);

    // 旧代进程"迟到"的崩溃退出：其信号已 disconnect，代次也不符，均不得生效。
    started.at(0)->fireFinished(1, QProcess::CrashExit);
    QCoreApplication::processEvents();
    QVERIFY(runtime.enabled());
    QCOMPARE(runtime.port(), quint16(9222));
}

void CdnTest::oldProcessIsReclaimedAfterRestart()
{
    // M1：每次配置切换都会 detach 旧 QProcess；finished 与 kill 兜底都必须
    // 经 finalizeProcess() 回收，否则长期运行会无界累积已结束的进程对象。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    QList<FakeProcess *> started;
    controller.setProcessFactory([&](QObject *parent) {
        auto *fake = new FakeProcess(parent);
        started.append(fake);
        return static_cast<QProcess *>(fake);
    });
    controller.setStdoutReader(readyTextFor);
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
        static_cast<FakeProcess *>(process)->fireReadyRead();
    });

    net::cdn::Config first;
    first.enabled = true;
    first.port = 9123;
    first.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(first);
    QVERIFY(waitFor([&]() { return started.size() == 1; }));
    QPointer<QProcess> oldProcess = started.at(0);

    net::cdn::Config second = first;
    second.port = 9222;
    controller.apply(second);
    QVERIFY(waitFor([&]() { return started.size() == 2; }));
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9222; }));
    // deleteLater 的 DeferredDelete 在真实事件循环里会处理；这里显式投递。
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(oldProcess.isNull());
    controller.stop();
}

QTEST_MAIN(CdnTest)
#include "tst_cdn.moc"
