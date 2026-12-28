#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QNetworkProxyQuery>
#include <QPointer>
#include <QProcess>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QTimer>

#include <memory>

#include "core/log/log_bus.h"
#include "net/cdn/cdnprobe.h"
#include "net/cdn/cdnproxy.h"
#include "net/cdn/connectproxy.h"
#include "net/cdn/dns_a.h"
#include "net/cdn/iplocation.h"
#include "net/contracts/cdn_dns_regions.h"

namespace {

// 假 QProcess：不真正拉起可执行文件，测试按需发 started/errorOccurred/finished。
// 这样"启动失败"和"started 永不到达"都能确定性地复现，不必真的挂一个进程。
// started 带 QPrivateSignal，派生类不能 emit，统一走元对象按名字调用信号。
class FakeProcess : public QProcess
{
public:
    using QProcess::QProcess;

    // M-14：维护独立生命周期状态，配合 Controller::setProcessLifecycleForTest
    // 让 Controller 的 state/terminate/kill 真正进入 Running、宽限与强杀路径。
    QProcess::ProcessState fakeState() const { return m_state; }
    QProcess::ExitStatus fakeExitStatus() const { return m_exitStatus; }
    int fakeExitCode() const { return m_exitCode; }
    // 计数放在可共享的堆对象里：Controller 收口后会 deleteLater 旧 QProcess，
    // 测试持有 counters() 的 shared_ptr 即可在进程被回收后继续安全读计数。
    struct Counters {
        int terminateCalls = 0;
        int killCalls = 0;
    };
    std::shared_ptr<Counters> counters() const { return m_counters; }
    int terminateCalls() const { return m_counters->terminateCalls; }
    int killCalls() const { return m_counters->killCalls; }
    void setExitOnTerminate(bool enabled) { m_exitOnTerminate = enabled; }
    void setExitOnKill(bool enabled) { m_exitOnKill = enabled; }
    void setAutoFinishOnExit(bool enabled) { m_autoFinishOnExit = enabled; }

    void fakeTerminate()
    {
        ++m_counters->terminateCalls;
        if (m_exitOnTerminate) {
            markExited(0, NormalExit);
        }
    }
    void fakeKill()
    {
        ++m_counters->killCalls;
        if (m_exitOnKill) {
            markExited(1, CrashExit);
        }
    }
    // 仅改状态、不发 finished：用于复现「kill 后进程未立即退出」与「迟到信号」。
    void markExited(int code = 0, ExitStatus status = NormalExit)
    {
        m_state = QProcess::NotRunning;
        m_exitCode = code;
        m_exitStatus = status;
        if (m_autoFinishOnExit) {
            fireFinished(code, status);
        }
    }

    void fireStarted()
    {
        m_state = QProcess::Running;
        QMetaObject::invokeMethod(this, "started", Qt::QueuedConnection);
    }
    void fireFailed(ProcessError error)
    {
        m_state = QProcess::NotRunning;
        QMetaObject::invokeMethod(this, "errorOccurred", Qt::QueuedConnection,
                                  Q_ARG(QProcess::ProcessError, error));
    }
    void fireFinished(int code = 0, ExitStatus status = NormalExit)
    {
        m_state = QProcess::NotRunning;
        m_exitCode = code;
        m_exitStatus = status;
        // finished / errorOccurred 不带 QPrivateSignal，派生类可直接发射；
        // 用 invokeMethod 按名字调用在 Qt 6.12 下不会激活连接（曾令 finished 路径假绿）。
        Q_EMIT finished(code, status);
    }
    // R2-P1-07：触发 stdout 就绪可读。内容由 Controller 的 StdoutReader 注入点
    // 提供（假进程无法向 QProcess 内部缓冲写数据）。
    void fireReadyRead()
    {
        QMetaObject::invokeMethod(this, "readyReadStandardOutput", Qt::QueuedConnection);
    }

private:
    QProcess::ProcessState m_state = QProcess::NotRunning;
    QProcess::ExitStatus m_exitStatus = QProcess::NormalExit;
    int m_exitCode = 0;
    const std::shared_ptr<Counters> m_counters = std::make_shared<Counters>();
    bool m_exitOnTerminate = true;
    bool m_exitOnKill = true;
    bool m_autoFinishOnExit = true;
};

// M-14：把 FakeProcess 状态机挂到 Controller 的生命周期适配层。
void installFakeLifecycle(net::cdn::Controller &controller)
{
    controller.setProcessLifecycleForTest({
        [](QProcess *p) { return static_cast<FakeProcess *>(p)->fakeState(); },
        [](QProcess *p) { static_cast<FakeProcess *>(p)->fakeTerminate(); },
        [](QProcess *p) { static_cast<FakeProcess *>(p)->fakeKill(); },
        [](QProcess *p) { return static_cast<FakeProcess *>(p)->fakeExitStatus(); },
        [](QProcess *p) { return static_cast<FakeProcess *>(p)->fakeExitCode(); },
    });
}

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

// 构造一条 DNS 应答：header + question + 若干 A / AAAA 记录。
// ipv6 为每条 16 字节的 AAAA RDATA；qtype 为 Question 的 QTYPE（默认 A）。
QByteArray makeAddressResponse(quint16 id, const QString &name,
                               const QStringList &ipv4,
                               const QList<QByteArray> &ipv6,
                               quint16 qtype = 1)
{
    QByteArray p;
    const auto put16 = [&p](quint16 v) {
        p.append(char((v >> 8) & 0xFF));
        p.append(char(v & 0xFF));
    };
    put16(id);
    put16(0x8180);          // QR=1, RD=1, RA=1, RCODE=0
    put16(1);               // QDCOUNT
    put16(quint16(ipv4.size() + ipv6.size()));
    put16(0);
    put16(0);
    // question
    for (const QByteArray &label : name.toLower().toLatin1().split('.')) {
        p.append(char(label.size()));
        p.append(label);
    }
    p.append(char(0));
    put16(qtype);           // QTYPE
    put16(1);               // QCLASS IN
    // answers：用压缩指针 0xC00C 指向 question 起始处
    for (const QString &addr : ipv4) {
        p.append(char(0xC0));
        p.append(char(0x0C));
        put16(1);           // TYPE A
        put16(1);           // CLASS IN
        put16(0);           // TTL 高 16 位
        put16(30);          // TTL 低 16 位
        put16(4);           // RDLENGTH
        for (const QByteArray &octet : addr.toLatin1().split('.')) {
            p.append(char(octet.toInt()));
        }
    }
    for (const QByteArray &addr : ipv6) {
        p.append(char(0xC0));
        p.append(char(0x0C));
        put16(28);          // TYPE AAAA
        put16(1);           // CLASS IN
        put16(0);           // TTL 高 16 位
        put16(30);          // TTL 低 16 位
        put16(16);          // RDLENGTH
        p.append(addr);
    }
    return p;
}

QByteArray makeAResponse(quint16 id, const QString &name, const QStringList &answers)
{
    return makeAddressResponse(id, name, answers, QList<QByteArray>());
}

// 从查询报文里取 QTYPE，便于注入路径按 A / AAAA 回不同答案。
quint16 queryTypeOf(const QByteArray &query)
{
    const int qnameEnd = query.indexOf(char(0), 12);
    if (qnameEnd < 0 || qnameEnd + 4 >= query.size()) {
        return 0;
    }
    return quint16((quint8(query.at(qnameEnd + 1)) << 8)
                   | quint8(query.at(qnameEnd + 2)));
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
    // M-04：kill 预算耗尽后不得回收存活进程或启动新进程争用端口。
    void killBudgetExhaustionNeverStartsSecondProcess();
    // M-14：生命周期适配层驱动的真实终止/宽限/kill/迟到信号/崩溃用例。
    void terminateWithinGraceRestartsWithoutKill();
    void terminateGraceExpiresThenKillFallbackRestarts();
    void lateFinishedFromKilledProcessDoesNotDoubleRestart();
    void naturalCrashReportsErrorAndResetsState();

    // CDN DNS：A/AAAA 查询报文/解析/去重与代次契约。
    void dnsQueryEncodesNameAndType();
    void dnsParseARecordsAndBoundaries();
    void dnsAaaaFormatCompressesZeroRun();
    void dnsResolverAggregatesAndDeduplicates();
    // M-01/M-02：生产 UDP 路径来源/Question 校验与非法报文不消耗 pending。
    void dnsUdpRejectsSpoofedSourceAndQuestion();

    // CDN 节点下拉框的地理位置查询：JSON 解析与批量注入回包。
    void dnsParseIpLocation();
    void dnsIpLocationResolverAggregates();
    void dnsIpLocationFallbackChain();

    // 地域 ECS 代表网段表：31 省三家运营商各 1 个 /24 + 只查指定服务器。
    void dnsRegionTableHasAllProvincesAndIsp();
    void dnsResolverUsesOnlyProvidedServers();
    // ECS UDP DNS（默认）：代表网段、RFC 7871 OPT/ECS 选项编码、查询构造与收口。
    void ecsSubnetsDerivedFromProvincialIsp();
    void ecsDnsQueryEncodesEdnsClientSubnet();
    void cdnDnsQueryForRegionUsesEcsAndPublicServers();
    void dnsResolverSendsEcsQueriesToServers();
    // HTTPDNS 备选：代表客户端 IP 派生、请求构造与响应解析、模式切换。
    void httpDnsClientIpsDerivedFromProvincialSubnets();
    void httpDnsRequestAndResponseParsing();
    // HTTPDNS 响应长度上限、2xx/Content-Length/chunked 完整性与失败计数。
    void httpDnsResponseCompleteness();
    // M-4：完整响应已收齐但对端不关连接时也必须收口（不能等硬超时丢地址）。
    void httpDnsCompleteResponseWithoutCloseIsAccepted();
    void cdnDnsQueryForRegionSwitchesMode();

    // 父子管道通信：配置变化通过 stdin 下发，子进程不重启。
    void controllerAppliesConfigOverPipeWithoutRestartingChild();
    void connectProxyAppliesNewAddressesWithoutRestart();

    // M-7：生命周期观察者——READY/启动失败/就绪超时/异常退出如实上报。
    void controllerStateNotifierReportsReadyThenExit();
    void controllerStateNotifierReportsStartTimeout();
    void controllerStateNotifierReportsFailedToStart();

    // H-1：CONNECT 代理的关闭语义与双向转发（端到端）。
    void connectProxyForwardsAllBytesWhenUpstreamClosesImmediately();
    void connectProxyForwardsClientPayloadBeforeClientClose();
    void connectProxyForwardsClientDataAfterTunnelEstablished();
    void connectProxyRejectsNonTargetAuthority();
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

void CdnTest::dnsQueryEncodesNameAndType()
{
    const QByteArray query = net::cdn::buildAQuery(0x1234, QStringLiteral("kyfw.12306.cn"));
    QVERIFY(!query.isEmpty());
    // header：ID(0x1234) / flags 0x0100 / QD=1 / AN=NS=AR=0
    QCOMPARE(quint8(query.at(0)), quint8(0x12));
    QCOMPARE(quint8(query.at(1)), quint8(0x34));
    QCOMPARE(quint8(query.at(2)), quint8(0x01));
    QCOMPARE(quint8(query.at(5)), quint8(0x01));
    // QNAME 结束符后的 QTYPE/QCLASS 必须是 A/IN
    const int qnameEnd = query.indexOf(char(0), 12);
    QVERIFY(qnameEnd > 12);
    QCOMPARE(quint8(query.at(qnameEnd + 1)), quint8(0));
    QCOMPARE(quint8(query.at(qnameEnd + 2)), quint8(1)); // QTYPE A = 00 01
    QCOMPARE(quint8(query.at(qnameEnd + 3)), quint8(0));
    QCOMPARE(quint8(query.at(qnameEnd + 4)), quint8(1)); // QCLASS IN = 00 01

#if defined(NET_CDN_DNS_IPV6)
    // AAAA 查询：QTYPE = 28(0x001C)，其余字段与 A 查询一致。
    const QByteArray aaaa = net::cdn::buildAaaaQuery(0x5678, QStringLiteral("kyfw.12306.cn"));
    QVERIFY(!aaaa.isEmpty());
    QCOMPARE(quint8(aaaa.at(0)), quint8(0x56));
    QCOMPARE(quint8(aaaa.at(1)), quint8(0x78));
    const int aaaaNameEnd = aaaa.indexOf(char(0), 12);
    QVERIFY(aaaaNameEnd > 12);
    QCOMPARE(quint8(aaaa.at(aaaaNameEnd + 1)), quint8(0));
    QCOMPARE(quint8(aaaa.at(aaaaNameEnd + 2)), quint8(28)); // QTYPE AAAA = 00 1C
    QCOMPARE(quint8(aaaa.at(aaaaNameEnd + 3)), quint8(0));
    QCOMPARE(quint8(aaaa.at(aaaaNameEnd + 4)), quint8(1)); // QCLASS IN
#else
    // 默认关闭 IPv6：AAAA 查询构造入口恒返回空。
    QVERIFY(net::cdn::buildAaaaQuery(0x5678, QStringLiteral("kyfw.12306.cn")).isEmpty());
#endif

    // 非法域名（空 label / 超长）返回空报文。
    QVERIFY(net::cdn::buildAQuery(1, QString()).isEmpty());
    QVERIFY(net::cdn::buildAQuery(1, QStringLiteral("a..b")).isEmpty());
    QVERIFY(net::cdn::buildAaaaQuery(1, QString()).isEmpty());
    QVERIFY(net::cdn::buildAaaaQuery(1, QStringLiteral("a..b")).isEmpty());
}

void CdnTest::dnsParseARecordsAndBoundaries()
{
    const QString host = QStringLiteral("kyfw.12306.cn");
    const QByteArray good = makeAResponse(7, host,
                                          { QStringLiteral("1.2.3.4"),
                                            QStringLiteral("5.6.7.8"),
                                            QStringLiteral("1.2.3.4") });
    // 事务号匹配 + 去重 + 保持顺序
    QCOMPARE(net::cdn::parseARecords(good, 7, host),
             QStringList({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") }));
    // 事务号不匹配必须丢弃（防串台）
    QVERIFY(net::cdn::parseARecords(good, 8, host).isEmpty());
    // 截断报文不得越界读取
    for (int cut = 0; cut < good.size(); ++cut) {
        const QByteArray truncated = good.left(cut);
        // 只要求不崩溃；结果可以是空或部分合法记录。
        (void)net::cdn::parseARecords(truncated, 7, host);
    }
    // RCODE 非 0（NXDOMAIN）无有效记录
    QByteArray nx = good;
    nx[3] = char(0x83);
    QVERIFY(net::cdn::parseARecords(nx, 7, host).isEmpty());

    // 同一份应答里同时含 A 与 AAAA：旧口径只收 IPv4，新口径两者都收。
    const QByteArray mixed = makeAddressResponse(
        9, host,
        { QStringLiteral("1.2.3.4") },
        { QByteArray::fromHex("20010db8000000000000000000000001") });
    QCOMPARE(net::cdn::parseARecords(mixed, 9, host),
             QStringList({ QStringLiteral("1.2.3.4") }));
#if defined(NET_CDN_DNS_IPV6)
    QCOMPARE(net::cdn::parseAddressRecords(mixed, 9, host),
             QStringList({ QStringLiteral("1.2.3.4"),
                           QStringLiteral("2001:db8::1") }));
#else
    QCOMPARE(net::cdn::parseAddressRecords(mixed, 9, host),
             QStringList({ QStringLiteral("1.2.3.4") }));
#endif
    // 新口径同样受事务号与 RCODE 约束
    QVERIFY(net::cdn::parseAddressRecords(mixed, 10, host).isEmpty());
    for (int cut = 0; cut < mixed.size(); ++cut) {
        (void)net::cdn::parseAddressRecords(mixed.left(cut), 9, host);
    }
}

void CdnTest::dnsAaaaFormatCompressesZeroRun()
{
#if !defined(NET_CDN_DNS_IPV6)
    return; // 默认未开启 IPv6：AAAA 格式化用例不参与默认构建
#else
    const QString host = QStringLiteral("kyfw.12306.cn");
    const QList<QByteArray> addresses = {
        QByteArray::fromHex("00000000000000000000000000000000"), // ::
        QByteArray::fromHex("00000000000000000000000000000001"), // ::1
        QByteArray::fromHex("20010db8000000000000000000000001"), // 2001:db8::1
        QByteArray::fromHex("20010db8000100000000000000000001"), // 2001:db8:1::1
        QByteArray::fromHex("20010db8000100020003000400050006"), // 无压缩
    };
    const QByteArray packet = makeAddressResponse(11, host, QStringList(), addresses);
    QCOMPARE(net::cdn::parseAddressRecords(packet, 11, host),
             QStringList({ QStringLiteral("::"),
                           QStringLiteral("::1"),
                           QStringLiteral("2001:db8::1"),
                           QStringLiteral("2001:db8:1::1"),
                           QStringLiteral("2001:db8:1:2:3:4:5:6") }));
#endif
}

void CdnTest::dnsResolverAggregatesAndDeduplicates()
{
    // 注入 querier：按查询报文的 QTYPE 回 A / AAAA 答案，含重叠地址。
    // 默认 12 台 × 1 类查询；开 IPv6 后 12 台 × 2 类查询。
    net::cdn::DnsResolver resolver(nullptr,
        [](quint16 id, const QString &, const QByteArray &query,
           std::function<void(const QByteArray &)> done) {
            const QString host = QStringLiteral("kyfw.12306.cn");
            const bool isAaaa = queryTypeOf(query) == 28;
            QByteArray packet;
            if (isAaaa) {
                packet = makeAddressResponse(id, host, QStringList(), {
                    QByteArray::fromHex("20010db8000000000000000000000001"),
                    QByteArray::fromHex("20010db8000000000000000000000002"),
                }, queryTypeOf(query));
            } else {
                packet = makeAddressResponse(id, host, {
                    QStringLiteral("10.0.0.1"), QStringLiteral("10.0.0.2"),
                }, QList<QByteArray>(), queryTypeOf(query));
            }
            QTimer::singleShot(0, [done, packet]() { done(packet); });
        }, 500);

    QStringList collected;
    // 显式传入 UDP 服务器组（无 ECS 网段，公共 DNS 清单由地域表提供）。
    net::CdnDnsQuery query;
    query.servers = QStringList{ QStringLiteral("1.1.1.1"), QStringLiteral("2.2.2.2") };
    resolver.start([&](const QStringList &addresses) {
        collected = addresses;
    }, query);
    QVERIFY(waitFor([&]() { return !collected.isEmpty(); }, 3000));
    // 回包到达顺序不确定；按集合语义比较去重结果。
    QStringList expected = { QStringLiteral("10.0.0.1"),
                             QStringLiteral("10.0.0.2") };
#if defined(NET_CDN_DNS_IPV6)
    expected << QStringLiteral("2001:db8::1") << QStringLiteral("2001:db8::2");
#endif
    collected.sort();
    expected.sort();
    QCOMPARE(collected, expected);
}

void CdnTest::dnsParseIpLocation()
{
    // ip-api：运营商按 isp → org → as 依次回退，直接拼在「区域 - 城市」后。
    QCOMPARE(net::cdn::parseIpApiLocation(
        R"({"status":"success","country":"China","regionName":"Shaanxi","city":"Xi'an","isp":"China Telecom"})"),
        QStringLiteral("Shaanxi - Xi'an · China Telecom"));
    QCOMPARE(net::cdn::parseIpApiLocation(
        R"({"status":"success","regionName":"Shaanxi","city":"Xi'an","org":"CHINANET"})"),
        QStringLiteral("Shaanxi - Xi'an · CHINANET"));
    QCOMPARE(net::cdn::parseIpApiLocation(
        R"({"status":"success","regionName":"Shaanxi","city":"Xi'an","as":"AS4134 CHINANET-BACKBONE"})"),
        QStringLiteral("Shaanxi - Xi'an · AS4134 CHINANET-BACKBONE"));
    QCOMPARE(net::cdn::parseIpApiLocation(
        R"({"status":"success","country":"China","regionName":"Shaanxi","city":"Xi'an"})"),
        QStringLiteral("Shaanxi - Xi'an"));
    QVERIFY(net::cdn::parseIpApiLocation(R"({"status":"fail","message":"quota exceeded"})").isEmpty());
    QVERIFY(net::cdn::parseIpApiLocation("not json").isEmpty());

    // ipwho.is：运营商信息在 connection 子对象里（isp / org / as）。
    QCOMPARE(net::cdn::parseIpWhoIsLocation(
        R"({"ip":"113.132.0.5","success":true,"country":"China","region":"Shaanxi","city":"Xi'an","connection":{"isp":"China Telecom","org":"CHINANET","asn":4134,"as":"AS4134 CHINANET-BACKBONE"}})"),
        QStringLiteral("Shaanxi - Xi'an · China Telecom"));
    QCOMPARE(net::cdn::parseIpWhoIsLocation(
        R"({"success":true,"region":"Shaanxi","city":"Xi'an","connection":{"org":"CHINANET"}})"),
        QStringLiteral("Shaanxi - Xi'an · CHINANET"));
    QCOMPARE(net::cdn::parseIpWhoIsLocation(
        R"({"success":true,"region":"Shaanxi","city":"Xi'an"})"),
        QStringLiteral("Shaanxi - Xi'an"));
    QVERIFY(net::cdn::parseIpWhoIsLocation(R"({"success":false,"message":"invalid ip"})").isEmpty());

    // ipinfo.io：org 字段给出 ASN 与运营商，如 "AS4134 CHINANET-BACKBONE"。
    QCOMPARE(net::cdn::parseIpInfoLocation(
        R"({"ip":"113.132.0.5","city":"Xi'an","region":"Shaanxi","country":"CN","org":"AS4134 CHINANET-BACKBONE"})"),
        QStringLiteral("Shaanxi - Xi'an · AS4134 CHINANET-BACKBONE"));
    QCOMPARE(net::cdn::parseIpInfoLocation(
        R"({"ip":"113.132.0.5","city":"Xi'an","region":"Shaanxi","country":"CN"})"),
        QStringLiteral("Shaanxi - Xi'an"));
    QVERIFY(net::cdn::parseIpInfoLocation(R"({"ip":"1.2.3.4"})").isEmpty());
}

void CdnTest::dnsIpLocationResolverAggregates()
{
    net::cdn::IpLocationResolver::Fetcher fetcher =
        [](const QUrl &url, std::function<void(QByteArray, bool)> done) {
            const QString target = url.toString();
            QByteArray body;
            if (target.contains(QStringLiteral("1.2.3.4"))) {
                // L-17：首选接口已改为 HTTPS 的 ipwho.is，响应体按其形状伪造。
                body = R"({"success":true,"country":"China","region":"Beijing","city":"Beijing","connection":{"isp":"China Telecom"}})";
            } else if (target.contains(QStringLiteral("5.6.7.8"))) {
                body = R"({"success":true,"country":"China"})";
            } else {
                body = "not json";
            }
            QTimer::singleShot(0, [done, body]() { done(body, true); });
        };
    net::cdn::IpLocationResolver resolver(nullptr, fetcher, 500);

    QMap<QString, QString> collected;
    bool delivered = false;
    resolver.start({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") },
                   [&](const QMap<QString, QString> &locations) {
                       collected = locations;
                       delivered = true;
                   });
    QVERIFY(waitFor([&]() { return delivered; }, 2000));
    QCOMPARE(collected.value(QStringLiteral("1.2.3.4")),
             QStringLiteral("Beijing - Beijing · China Telecom"));
    QCOMPARE(collected.value(QStringLiteral("5.6.7.8")),
             QStringLiteral("China"));
}

void CdnTest::dnsIpLocationFallbackChain()
{
    const QList<net::cdn::IpLocationEndpoint> &endpoints = net::cdn::ipLocationEndpoints();
    QCOMPARE(endpoints.size(), 3);
    // L-17：首选改为 HTTPS 接口，明文 ip-api 降为最后兜底。
    QCOMPARE(endpoints.first().urlPrefix, QStringLiteral("https://ipwho.is/"));
    QCOMPARE(endpoints.at(1).urlPrefix, QStringLiteral("https://ipinfo.io/"));
    QCOMPARE(endpoints.at(2).urlPrefix, QStringLiteral("http://ip-api.com/json/"));
    QVERIFY(endpoints.at(2).urlSuffix.contains(QStringLiteral("isp,org,as")));
    for (const net::cdn::IpLocationEndpoint &endpoint : endpoints) {
        QVERIFY(endpoint.parse != nullptr);
    }

    // ipwho.is 网络出错、ipinfo.io 应答但无运营商，最终由 ip-api 给出位置与运营商。
    QStringList urls;
    net::cdn::IpLocationResolver::Fetcher fetcher =
        [&](const QUrl &url, std::function<void(QByteArray, bool)> done) {
            urls << url.toString();
            QByteArray body;
            bool ok = true;
            if (url.toString().contains(QStringLiteral("ipwho.is"))) {
                ok = false;
            } else if (url.toString().contains(QStringLiteral("ipinfo.io"))) {
                // ipinfo.io 有应答但解析不出位置（缺字段）→ 继续回退到 ip-api。
                body = "not json";
            } else {
                body = R"({"status":"success","country":"China","regionName":"Shaanxi","city":"Xi'an","isp":"AS4134 CHINANET-BACKBONE"})";
            }
            QTimer::singleShot(0, [done, body, ok]() { done(body, ok); });
        };
    net::cdn::IpLocationResolver resolver(nullptr, fetcher, 500);
    QMap<QString, QString> collected;
    bool delivered = false;
    resolver.start({ QStringLiteral("113.132.0.5") },
                   [&](const QMap<QString, QString> &locations) {
                       collected = locations;
                       delivered = true;
                   });
    QVERIFY(waitFor([&]() { return delivered; }, 3000));
    QCOMPARE(collected.value(QStringLiteral("113.132.0.5")),
             QStringLiteral("Shaanxi - Xi'an · AS4134 CHINANET-BACKBONE"));
    QCOMPARE(urls.size(), 3);
    QVERIFY(urls.at(0).startsWith(QStringLiteral("https://ipwho.is/113.132.0.5")));
    QVERIFY(urls.at(1).startsWith(QStringLiteral("https://ipinfo.io/113.132.0.5/json")));
    QVERIFY(urls.at(2).startsWith(QStringLiteral("http://ip-api.com/json/113.132.0.5")));
    QVERIFY(urls.at(2).contains(QStringLiteral("isp,org,as")));

    // 全部接口失败：收口为空串，每个接口仅请求一次。
    urls.clear();
    delivered = false;
    collected.clear();
    net::cdn::IpLocationResolver allFail(nullptr,
        [&](const QUrl &url, std::function<void(QByteArray, bool)> done) {
            urls << url.toString();
            QTimer::singleShot(0, [done]() { done("not json", false); });
        }, 500);
    allFail.start({ QStringLiteral("1.1.1.1") },
                  [&](const QMap<QString, QString> &locations) {
                      collected = locations;
                      delivered = true;
                  });
    QVERIFY(waitFor([&]() { return delivered; }, 3000));
    QCOMPARE(urls.size(), 3);
    QVERIFY(collected.value(QStringLiteral("1.1.1.1")).isEmpty());

    // 主接口成功：不再请求后续接口，结果带运营商。
    urls.clear();
    delivered = false;
    collected.clear();
    net::cdn::IpLocationResolver primary(nullptr,
        [&](const QUrl &url, std::function<void(QByteArray, bool)> done) {
            urls << url.toString();
            QTimer::singleShot(0, [done]() {
                // L-17：首选接口是 ipwho.is，响应体按其形状伪造。
                done(R"({"success":true,"country":"China","region":"Beijing","city":"Beijing","connection":{"isp":"China Telecom"}})", true);
            });
        }, 500);
    primary.start({ QStringLiteral("2.2.2.2") },
                  [&](const QMap<QString, QString> &locations) {
                      collected = locations;
                      delivered = true;
                  });
    QVERIFY(waitFor([&]() { return delivered; }, 3000));
    QCOMPARE(urls.size(), 1);
    QCOMPARE(collected.value(QStringLiteral("2.2.2.2")),
             QStringLiteral("Beijing - Beijing · China Telecom"));
}

void CdnTest::dnsRegionTableHasAllProvincesAndIsp()
{
    const QVector<net::CdnDnsRegion> &regions = net::cdnDnsRegions();
    // 31 省，无海外组，无空 key 的「全国通用」公共 DNS 兜底项。
    QCOMPARE(regions.size(), 31);
    QCOMPARE(regions.first().key, QStringLiteral("beijing"));
    for (const net::CdnDnsRegion &region : regions) {
        QVERIFY2(!region.key.isEmpty(), qPrintable(region.name + QStringLiteral(" 的 key 为空")));
        QVERIFY2(region.name != QStringLiteral("海外"), qPrintable(region.name + QStringLiteral(" 不应存在海外组")));
    }

    // 每省都要有电信/联通/移动三家，且每家恰好一个 /24 代表网段，全局不重复。
    int provinceWithAllIsp = 0;
    QStringList allSubnets;
    for (const net::CdnDnsRegion &region : regions) {
        QStringList ispNames;
        for (const net::CdnDnsIspSubnet &isp : region.isps) {
            ispNames << isp.isp;
            QVERIFY2(isp.subnet.endsWith(QLatin1String("/24")),
                     qPrintable(region.name + QStringLiteral(" 的 ") + isp.isp
                                + QStringLiteral(" 网段不是 /24：") + isp.subnet));
            QVERIFY2(!allSubnets.contains(isp.subnet),
                     qPrintable(region.name + isp.isp + QStringLiteral(" 网段重复：") + isp.subnet));
            QVERIFY2(isp.isp != QStringLiteral("移动")
                     || !isp.subnet.startsWith(QLatin1String("111.")),
                     qPrintable(region.name + QStringLiteral(" 移动不得使用 111.* 网段：") + isp.subnet));
            allSubnets << isp.subnet;
        }
        if (ispNames.contains(QStringLiteral("电信"))
            && ispNames.contains(QStringLiteral("联通"))
            && ispNames.contains(QStringLiteral("移动"))) {
            ++provinceWithAllIsp;
        }
        QVERIFY2(!net::ecsSubnetsForRegion(region.key).isEmpty(),
                 qPrintable(region.name + QStringLiteral(" 代表网段为空")));
    }
    QCOMPARE(provinceWithAllIsp, 31);
    QCOMPARE(allSubnets.size(), 93);

    // 归属回归：按 ipcn.chacuo.net 运营商分省表，218.30.19.0/24 与
    // 111.18.104.0/24 实际归属北京，不得作为陕西代表网段。
    QVERIFY(!allSubnets.contains(QStringLiteral("218.30.19.0/24")));
    QVERIFY(!allSubnets.contains(QStringLiteral("111.18.104.0/24")));
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("shaanxi"))
            .contains(QStringLiteral("113.132.0.0/24")));
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("shaanxi"))
            .contains(QStringLiteral("39.137.10.0/24")));
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("gansu"))
            .contains(QStringLiteral("36.138.246.0/24")));
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("tianjin"))
            .contains(QStringLiteral("123.150.0.0/24")));
    // 移动代表网段不再使用 111.*（国际库常粗粒度归北京），广西/海南换为 ipcn 本省段。
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("guangxi"))
            .contains(QStringLiteral("39.137.138.0/24")));
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("hainan"))
            .contains(QStringLiteral("39.134.136.0/24")));

    // 公共递归 DNS 固定为腾讯 DNSPod / 阿里 DNS。
    QCOMPARE(net::cdnDnsServers(),
             QStringList({ QStringLiteral("119.29.29.29"), QStringLiteral("223.5.5.5") }));

    // 已移除的海外组 key 不再匹配任何地域。
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("overseas")).isEmpty());
    QVERIFY(net::cdnDnsQueryForRegion(QStringLiteral("overseas")).servers.isEmpty());

    // 空 key 回退到首项（北京）；未知 key 返回空。
    QCOMPARE(net::ecsSubnetsForRegion(QString()),
             net::ecsSubnetsForRegion(QStringLiteral("beijing")));
    QVERIFY(net::ecsSubnetsForRegion(QStringLiteral("__nope__")).isEmpty());
}

void CdnTest::dnsResolverUsesOnlyProvidedServers()
{
    // 注入 querier 记录被查询的服务器；只应查传入的 3 台。
    const QStringList group = { QStringLiteral("1.1.1.1"),
                                QStringLiteral("2.2.2.2"),
                                QStringLiteral("3.3.3.3") };
    QStringList queriedServers;
    net::cdn::DnsResolver resolver(nullptr,
        [&](quint16 id, const QString &server, const QByteArray &query,
            std::function<void(const QByteArray &)> done) {
            Q_UNUSED(query)
            queriedServers << server;
            const QString host = QStringLiteral("kyfw.12306.cn");
            const QByteArray packet = makeAddressResponse(id, host,
                QStringList{ QStringLiteral("10.9.8.7") }, QList<QByteArray>());
            QTimer::singleShot(0, [done, packet]() { done(packet); });
        }, 500);

    QStringList collected;
    net::CdnDnsQuery query;
    query.servers = group;
    resolver.start([&](const QStringList &addresses) { collected = addresses; }, query);
    QVERIFY(waitFor([&]() { return !collected.isEmpty(); }, 3000));

    queriedServers.sort();
    QStringList expected = group;
    expected.sort();
    QCOMPARE(queriedServers, expected);
    QCOMPARE(collected, QStringList{ QStringLiteral("10.9.8.7") });
}

void CdnTest::ecsSubnetsDerivedFromProvincialIsp()
{
    // 每省电信/联通/移动各一个代表网段，共 93 条，均为合法 IPv4 CIDR。
    int total = 0;
    for (const net::CdnDnsRegion &region : net::cdnDnsRegions()) {
        const QStringList subnets = net::ecsSubnetsForRegion(region.key);
        QCOMPARE(subnets.size(), 3);
        QCOMPARE(region.isps.size(), 3);
        for (const net::CdnDnsIspSubnet &isp : region.isps) {
            QVERIFY(subnets.contains(isp.subnet));
            const QByteArray query = net::cdn::buildAQuery(1, QStringLiteral("kyfw.12306.cn"),
                                                           isp.subnet);
            QVERIFY2(!query.isEmpty(),
                     qPrintable(region.name + isp.isp + QStringLiteral(" 网段非法：") + isp.subnet));
        }
        ++total;
    }
    QCOMPARE(total, 31);
}

void CdnTest::ecsDnsQueryEncodesEdnsClientSubnet()
{
    const QString host = QStringLiteral("kyfw.12306.cn");
    const QString subnet = QStringLiteral("219.141.136.0/24");
    const QByteArray plain = net::cdn::buildAQuery(0x1234, host);
    const QByteArray ecs = net::cdn::buildAQuery(0x1234, host, subnet);
    // 标准头（12 字节）+ Question（15 字节 QNAME + 4 字节 QTYPE/QCLASS）= 31 字节。
    QCOMPARE(plain.size(), 31);
    QCOMPARE(quint8(plain.at(10)), 0);
    QCOMPARE(quint8(plain.at(11)), 0);
    QCOMPARE(ecs.size(), 31 + 11 + 11); // OPT 头 11 字节 + ECS 选项 11 字节 = 22 字节
    // ID / QDCOUNT / ANCOUNT / NSCOUNT / ARCOUNT=1。
    QCOMPARE(quint8(ecs.at(0)), 0x12);
    QCOMPARE(quint8(ecs.at(1)), 0x34);
    QCOMPARE(quint8(ecs.at(5)), 1);
    QCOMPARE(quint8(ecs.at(10)), 0);
    QCOMPARE(quint8(ecs.at(11)), 1);

    const int opt = 31;
    QCOMPARE(quint8(ecs.at(opt)), 0);                    // OPT NAME = root
    QCOMPARE(quint16((quint8(ecs.at(opt + 1)) << 8) | quint8(ecs.at(opt + 2))),
             quint16(41));                               // TYPE OPT
    QCOMPARE(quint16((quint8(ecs.at(opt + 3)) << 8) | quint8(ecs.at(opt + 4))),
             net::cdn::kEcsUdpPayloadSize);              // CLASS = UDP payload size
    QCOMPARE(quint16((quint8(ecs.at(opt + 9)) << 8) | quint8(ecs.at(opt + 10))),
             quint16(11));                               // RDLENGTH
    const int option = opt + 11;
    QCOMPARE(quint16((quint8(ecs.at(option)) << 8) | quint8(ecs.at(option + 1))),
             net::cdn::kEcsOptionCode);                  // OPTION-CODE = 8
    QCOMPARE(quint16((quint8(ecs.at(option + 2)) << 8) | quint8(ecs.at(option + 3))),
             quint16(7));                                // 4 + 3 字节地址
    QCOMPARE(quint16((quint8(ecs.at(option + 4)) << 8) | quint8(ecs.at(option + 5))),
             quint16(1));                                // FAMILY = IPv4
    QCOMPARE(quint8(ecs.at(option + 6)), quint8(24));    // SOURCE PREFIX-LENGTH
    QCOMPARE(quint8(ecs.at(option + 7)), quint8(0));     // SCOPE PREFIX-LENGTH
    QCOMPARE(ecs.mid(option + 8, 3), QByteArray::fromHex("DB8D88")); // 219.141.136

    // 非 /24 前缀：ADDRESS 只保留前缀有效字节并清零主机位。
    const QByteArray ecs20 = net::cdn::buildAQuery(1, host, QStringLiteral("219.141.136.0/20"));
    QVERIFY(!ecs20.isEmpty());
    QCOMPARE(quint8(ecs20.at(option + 6)), quint8(20));
    QCOMPARE(quint16((quint8(ecs20.at(option + 2)) << 8) | quint8(ecs20.at(option + 3))),
             quint16(7)); // ceil(20/8)=3 字节
    QCOMPARE(ecs20.mid(option + 8, 3), QByteArray::fromHex("DB8D80"));

    // 非法 CIDR 必须拒绝，不发出带错 ECS 的查询。
    for (const QString &bad : { QStringLiteral("not-an-ip"),
                                QStringLiteral("999.1.2.3/24"),
                                QStringLiteral("219.141.136.0"),
                                QStringLiteral("219.141.136.0/33"),
                                QStringLiteral("219.141.136.0/0"),
                                QStringLiteral("219.141.136.0/24/24") }) {
        QVERIFY2(net::cdn::buildAQuery(1, host, bad).isEmpty(), qPrintable(bad));
    }

    // 带 OPT 附加段的应答仍按 Answer 段解析，不因 Additional 而误判。
    const QByteArray answer = makeAddressResponse(0x1234, host,
        { QStringLiteral("112.91.160.84") }, QList<QByteArray>());
    QCOMPARE(net::cdn::parseARecords(answer, 0x1234, host),
             QStringList{ QStringLiteral("112.91.160.84") });
}

void CdnTest::cdnDnsQueryForRegionUsesEcsAndPublicServers()
{
    const net::CdnDnsQuery beijing = net::cdnDnsQueryForRegion(QStringLiteral("beijing"));
    QCOMPARE(beijing.mode, QLatin1String(net::kCdnDnsModeEcs));
    QVERIFY(beijing.clientIps.isEmpty());
    QCOMPARE(beijing.servers, net::cdnDnsServers());
    QCOMPARE(beijing.subnets, net::ecsSubnetsForRegion(QStringLiteral("beijing")));
    QCOMPARE(beijing.subnets.size(), 3);
    QVERIFY(beijing.subnets.contains(QStringLiteral("219.141.136.0/24")));
    QVERIFY(beijing.subnets.contains(QStringLiteral("123.123.123.0/24")));
    QVERIFY(beijing.subnets.contains(QStringLiteral("221.130.33.0/24")));

    // 空 key 回退北京。
    const net::CdnDnsQuery fallback = net::cdnDnsQueryForRegion(QString());
    QCOMPARE(fallback.subnets, beijing.subnets);
    QCOMPARE(fallback.servers, beijing.servers);

    // 已移除的海外组不再构造查询描述。
    const net::CdnDnsQuery overseas = net::cdnDnsQueryForRegion(QStringLiteral("overseas"));
    QVERIFY(overseas.subnets.isEmpty());
    QVERIFY(overseas.servers.isEmpty());

    // 未知 key 无目标，直接回调空结果。
    const net::CdnDnsQuery unknown = net::cdnDnsQueryForRegion(QStringLiteral("__nope__"));
    QVERIFY(unknown.subnets.isEmpty());
    QVERIFY(unknown.servers.isEmpty());
}

void CdnTest::dnsResolverSendsEcsQueriesToServers()
{
    const QStringList subnets = { QStringLiteral("219.141.136.0/24"),
                                  QStringLiteral("123.123.123.0/24"),
                                  QStringLiteral("221.130.33.0/24") };
    QStringList queriedServers;
    QList<QByteArray> queriedPackets;
    core::LogBus log;
    QString lastLog;
    connect(&log, &core::LogBus::messageLogged, this,
            [&](const QDateTime &, const QString &msg) {
                if (msg.contains(QStringLiteral("CDN DNS 解析"))) {
                    lastLog = msg;
                }
            });
    net::cdn::DnsResolver resolver(&log,
        [&](quint16 id, const QString &server, const QByteArray &packet,
            std::function<void(const QByteArray &)> done) {
            queriedServers << server;
            queriedPackets << packet;
            const QByteArray reply = makeAddressResponse(id, QStringLiteral("kyfw.12306.cn"),
                QStringList{ QStringLiteral("112.91.160.84") }, QList<QByteArray>());
            QTimer::singleShot(0, [done, reply]() { done(reply); });
        }, 500);

    QStringList collected;
    net::CdnDnsQuery query;
    query.subnets = subnets;
    query.servers = net::cdnDnsServers();
    resolver.start([&](const QStringList &addresses) { collected = addresses; }, query);
    QVERIFY(waitFor([&]() { return !collected.isEmpty(); }, 3000));

    // 2 台服务器 × 3 个代表网段 = 6 条带 ECS 的查询，结果去重。
    QCOMPARE(queriedServers.size(), 6);
    QCOMPARE(queriedPackets.size(), 6);
    QStringList foundSubnets;
    for (const QByteArray &packet : queriedPackets) {
        QCOMPARE(quint8(packet.at(11)), quint8(1)); // ARCOUNT=1（OPT）
        const int option = 31 + 11;
        QCOMPARE(quint16((quint8(packet.at(option)) << 8) | quint8(packet.at(option + 1))),
                 net::cdn::kEcsOptionCode);
        QCOMPARE(quint8(packet.at(option + 6)), quint8(24));
        const QByteArray addr = packet.mid(option + 8, 3);
        foundSubnets << QStringLiteral("%1.%2.%3.0/24")
                            .arg(static_cast<uchar>(addr.at(0)))
                            .arg(static_cast<uchar>(addr.at(1)))
                            .arg(static_cast<uchar>(addr.at(2)));
    }
    foundSubnets.sort();
    QStringList expectedSubnets = subnets;
    expectedSubnets.sort();
    for (int i = 0; i < expectedSubnets.size(); ++i) {
        QCOMPARE(foundSubnets.at(i * 2), expectedSubnets.at(i));
        QCOMPARE(foundSubnets.at(i * 2 + 1), expectedSubnets.at(i));
    }
    QCOMPARE(collected, QStringList{ QStringLiteral("112.91.160.84") });
    QVERIFY2(lastLog.contains(QStringLiteral("ECS"))
             && lastLog.contains(QStringLiteral("发出 6 条查询，应答 6 / 无应答 0，得到 1 条地址记录")),
             qPrintable(lastLog));
}

void CdnTest::dnsUdpRejectsSpoofedSourceAndQuestion()
{
    // M-01/M-02：生产 UDP 路径必须丢弃伪造来源、垃圾报文与 Question 不符的应答，
    // 且这些非法报文不得消耗 pending；只有真实期望服务器的合法回包才能收口。
    QUdpSocket fakeServer;
    QVERIFY(fakeServer.bind(QHostAddress::LocalHost, 0));
    const quint16 port = fakeServer.localPort();

    net::cdn::DnsResolver resolver(nullptr, {}, 500);
    resolver.setDnsPortForTest(port);
    QStringList collected;
    int callbacks = 0;
    net::CdnDnsQuery query;
    query.servers = { QStringLiteral("127.0.0.1") };
    query.subnets = { QStringLiteral("219.141.136.0/24") };
    resolver.start([&](const QStringList &addresses) {
        collected = addresses;
        ++callbacks;
    }, query);

    QVERIFY(waitFor([&]() { return fakeServer.hasPendingDatagrams(); }));
    const QNetworkDatagram req = fakeServer.receiveDatagram();
    const QByteArray queryPacket = req.data();
    QVERIFY(queryPacket.size() >= 12);
    QCOMPARE(quint8(queryPacket.at(11)), quint8(1)); // 带 ECS 的 OPT 记录
    // 事务号由随机源生成，不随轮次固定递增。
    const quint16 id = quint16((quint8(queryPacket.at(0)) << 8) | quint8(queryPacket.at(1)));
    const QString host = QStringLiteral("kyfw.12306.cn");
    const QByteArray good = makeAddressResponse(id, host, { QStringLiteral("203.0.113.7") },
                                                 QList<QByteArray>());
    QCOMPARE(net::cdn::parseARecords(good, id, host),
             QStringList({ QStringLiteral("203.0.113.7") }));

    // 1) 任意 2 字节垃圾包（旧实现靠它就能消解 pending）。
    fakeServer.writeDatagram(QByteArray("\x00\x00", 2), QHostAddress::LocalHost, req.senderPort());
    // 2) 事务号命中但 Question 的 QNAME 不符。
    const QByteArray wrongName = makeAddressResponse(id, QStringLiteral("evil.example.com"),
                                                     { QStringLiteral("198.51.100.9") },
                                                     QList<QByteArray>());
    fakeServer.writeDatagram(wrongName, QHostAddress::LocalHost, req.senderPort());
    // 3) 应答来源端口非本轮 DNS 端口（用另一个本地 socket 发送合法内容）。
    QUdpSocket wrongSource;
    QVERIFY(wrongSource.bind(QHostAddress::LocalHost, 0));
    QVERIFY(wrongSource.localPort() != port);
    wrongSource.writeDatagram(good, QHostAddress::LocalHost, req.senderPort());
    QCoreApplication::processEvents();
    QTest::qWait(60);
    QCoreApplication::processEvents();
    QCOMPARE(callbacks, 0); // 非法报文不得消解 pending

    // 4) 合法回包（正确来源、ID、Question）才收口。
    QCOMPARE(fakeServer.writeDatagram(good, QHostAddress::LocalHost, req.senderPort()),
             qint64(good.size()));
    QVERIFY(waitFor([&]() { return callbacks == 1; }));
    QCOMPARE(collected, QStringList({ QStringLiteral("203.0.113.7") }));

    // 5) 重复合法回包不得二次回调。
    fakeServer.writeDatagram(good, QHostAddress::LocalHost, req.senderPort());
    QTest::qWait(60);
    QCOMPARE(callbacks, 1);
}

void CdnTest::killBudgetExhaustionNeverStartsSecondProcess()
{
    // M-04 / M-14：通过真实生命周期适配层复现「宽限后 kill，但旧进程仍存活」。
    // 此时绝不能 deleteLater 旧 QProcess，也绝不能启动新代理争用端口。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    controller.setTerminateGraceMsForTest(10);
    controller.setKillWaitBudgetMs(20); // 20ms 预算耗尽后转低频轮询
    installFakeLifecycle(controller);

    QList<FakeProcess *> spawned;
    controller.setProcessFactory([&](QObject *parent) {
        auto *fake = new FakeProcess(parent);
        fake->setExitOnTerminate(false);
        fake->setExitOnKill(false);
        fake->setAutoFinishOnExit(false);
        spawned.append(fake);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
    });

    net::cdn::Config config;
    config.enabled = true;
    config.port = 9123;
    config.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(config);
    QVERIFY(waitFor([&]() { return spawned.size() == 1; }));
    QPointer<QProcess> first = spawned.first();

    controller.stop();
    controller.apply(config); // 终止期间请求新配置
    // grace 到期后 kill + waitAfterKill 预算耗尽；旧进程仍报告 Running。
    QVERIFY(waitFor([&]() { return spawned.at(0)->killCalls() == 1; }, 1000));
    QTest::qWait(80);
    QCOMPARE(spawned.size(), 1); // 绝不启动第二个进程
    QVERIFY(!first.isNull());    // 绝不对存活进程 deleteLater
    QCOMPARE(spawned.at(0)->terminateCalls(), 1);
    QCOMPARE(spawned.at(0)->killCalls(), 1);

    // 旧进程真正退出后，低频轮询发现 NotRunning，待应用配置才允许收口并启动新进程。
    spawned.at(0)->markExited();
    QVERIFY(waitFor([&]() { return spawned.size() == 2; }, 2000));
    controller.stop();
}

void CdnTest::terminateWithinGraceRestartsWithoutKill()
{
    // M-14：terminate() 在宽限期内令进程正常退出，finished 立即收口并重启，
    // 绝不触发 kill 兜底。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    controller.setTerminateGraceMsForTest(300);
    installFakeLifecycle(controller);
    controller.setStdoutReader(readyTextFor);

    QList<FakeProcess *> spawned;
    controller.setProcessFactory([&](QObject *parent) {
        auto *fake = new FakeProcess(parent);
        spawned.append(fake);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
        static_cast<FakeProcess *>(process)->fireReadyRead();
    });

    net::cdn::Config first;
    first.enabled = true;
    first.port = 9123;
    first.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(first);
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9123; }));

    net::cdn::Config second = first;
    second.port = 9222;
    // terminate 成功后旧进程会被 finalizeProcess 回收，计数须在事件循环派发前读取。
    controller.apply(second);
    QCOMPARE(spawned.at(0)->terminateCalls(), 1);
    QCOMPARE(spawned.at(0)->killCalls(), 0);
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9222; }));
    QCOMPARE(spawned.size(), 2);
    controller.stop();
}

void CdnTest::terminateGraceExpiresThenKillFallbackRestarts()
{
    // M-14：terminate() 无效时宽限计时到期才 kill；kill 后由 waitAfterKill
    // 轮询确认 state()==NotRunning，再经 fromKillFallback 延迟一拍启动新进程。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    controller.setTerminateGraceMsForTest(40);
    controller.setKillWaitBudgetMs(300);
    installFakeLifecycle(controller);
    controller.setStdoutReader(readyTextFor);

    QList<FakeProcess *> spawned;
    std::shared_ptr<FakeProcess::Counters> firstCounters;
    controller.setProcessFactory([&](QObject *parent) {
        auto *fake = new FakeProcess(parent);
        if (spawned.isEmpty()) {
            fake->setExitOnTerminate(false);
            fake->setAutoFinishOnExit(false); // 不发 finished，强制走 waitAfterKill 轮询
            firstCounters = fake->counters();
        }
        spawned.append(fake);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
        static_cast<FakeProcess *>(process)->fireReadyRead();
    });

    net::cdn::Config first;
    first.enabled = true;
    first.port = 9123;
    first.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(first);
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9123; }));
    QPointer<QProcess> oldProcess = spawned.at(0);

    net::cdn::Config second = first;
    second.port = 9222;
    QElapsedTimer elapsed;
    elapsed.start();
    controller.apply(second);
    QCOMPARE(firstCounters->terminateCalls, 1);
    QCOMPARE(firstCounters->killCalls, 0); // 宽限期未到不得强杀
    // 收口路径会对旧 FakeProcess 调 deleteLater，processEvents 派发 DeferredDelete
    // 后 spawned.at(0) 即悬空；通过共享计数读强杀次数，避免 use-after-free。
    QVERIFY(waitFor([&]() { return firstCounters->killCalls == 1; }, 1000));
    QVERIFY2(elapsed.elapsed() >= 30, "必须在宽限期后才 kill，不得立即强杀");
    QVERIFY(waitFor([&]() {
        return spawned.size() == 2 && runtime.enabled() && runtime.port() == 9222;
    }, 2000));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(oldProcess.isNull());
    controller.stop();
}

void CdnTest::lateFinishedFromKilledProcessDoesNotDoubleRestart()
{
    // M-14：fromKillFallback 延迟重启后，被 kill 的旧进程迟到的 finished
    // 不得再次收口、启动第三个进程或改写新代 runtime。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    controller.setTerminateGraceMsForTest(10);
    installFakeLifecycle(controller);
    controller.setStdoutReader(readyTextFor);

    controller.setKillWaitBudgetMs(300);
    QList<FakeProcess *> spawned;
    controller.setProcessFactory([&](QObject *parent) {
        auto *fake = new FakeProcess(parent);
        if (spawned.isEmpty()) {
            fake->setExitOnTerminate(false);
            fake->setExitOnKill(false); // kill 后仍存活，等待迟到的 finished 竞态
            fake->setAutoFinishOnExit(false);
        }
        spawned.append(fake);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
        static_cast<FakeProcess *>(process)->fireReadyRead();
    });

    net::cdn::Config first;
    first.enabled = true;
    first.port = 9123;
    first.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(first);
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9123; }));

    net::cdn::Config second = first;
    second.port = 9222;
    controller.apply(second);
    QVERIFY(waitFor([&]() { return spawned.at(0)->killCalls() == 1; }, 1000));
    // kill 之后迟到的 finished 与 waitAfterKill 轮询竞态：一次性闸门只允许收口一次。
    spawned.at(0)->markExited(1, QProcess::CrashExit);
    spawned.at(0)->fireFinished(1, QProcess::CrashExit);
    QVERIFY(waitFor([&]() {
        return spawned.size() == 2 && runtime.enabled() && runtime.port() == 9222;
    }, 2000));
    QTest::qWait(60);
    QCOMPARE(spawned.size(), 2);
    QVERIFY(runtime.enabled());
    QCOMPARE(runtime.port(), quint16(9222));
    controller.stop();
}

void CdnTest::naturalCrashReportsErrorAndResetsState()
{
    // M-14：自然崩溃走 onProcessFinished 异常退出分支：上报 lastError、
    // 回落 runtime、回收残留进程，且状态机回到 Idle 允许后续重新启用。
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    installFakeLifecycle(controller);
    controller.setStdoutReader(readyTextFor);

    QList<FakeProcess *> spawned;
    controller.setProcessFactory([&](QObject *parent) {
        auto *fake = new FakeProcess(parent);
        spawned.append(fake);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
        static_cast<FakeProcess *>(process)->fireReadyRead();
    });

    net::cdn::Config config;
    config.enabled = true;
    config.port = 9123;
    config.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(config);
    QVERIFY(waitFor([&]() { return runtime.enabled() && runtime.port() == 9123; }));
    QPointer<QProcess> first = spawned.first();

    spawned.at(0)->fireFinished(1, QProcess::CrashExit);
    QVERIFY(waitFor([&]() { return controller.lastError().contains(QStringLiteral("退出")); }));
    QVERIFY(!runtime.enabled());
    QVERIFY(!controller.isRunning());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(first.isNull());

    // Idle 恢复后重新 apply 应能再次启动。
    controller.apply(config);
    QVERIFY(waitFor([&]() {
        return spawned.size() == 2 && runtime.enabled() && runtime.port() == 9123;
    }, 2000));
    controller.stop();
}

void CdnTest::httpDnsClientIpsDerivedFromProvincialSubnets()
{
    int total = 0;
    for (const net::CdnDnsRegion &region : net::cdnDnsRegions()) {
        const QStringList clients = net::httpDnsClientIpsForRegion(region.key);
        QCOMPARE(clients.size(), region.isps.size());
        for (const QString &client : clients) {
            const QStringList octets = client.split(QLatin1Char('.'));
            QCOMPARE(octets.size(), 4);
            QCOMPARE(octets.at(3), QStringLiteral("50"));
        }
        total += clients.size();
    }
    QCOMPARE(total, 93);
    QCOMPARE(net::httpDnsClientIpsForRegion(QString()),
             net::httpDnsClientIpsForRegion(QStringLiteral("beijing")));
    QVERIFY(net::httpDnsClientIpsForRegion(QStringLiteral("__nope__")).isEmpty());
    QVERIFY(net::httpDnsClientIpForSubnet(QStringLiteral("not-a-cidr")).isEmpty());
    QVERIFY(net::httpDnsClientIpForSubnet(QStringLiteral("999.1.2.3/24")).isEmpty());
    QVERIFY(net::httpDnsClientIpForSubnet(QStringLiteral("219.141.136.0/33")).isEmpty());
    QCOMPARE(net::httpDnsClientIpForSubnet(QStringLiteral("219.141.136.50/24")),
             QStringLiteral("219.141.136.50"));
}

void CdnTest::httpDnsRequestAndResponseParsing()
{
    const QByteArray request = net::cdn::buildHttpDnsRequest(QStringLiteral("219.141.136.50"));
    QVERIFY(request.startsWith("GET /d?dn=kyfw.12306.cn&ip=219.141.136.50 HTTP/1.1\r\n"));
    QVERIFY(request.contains("Host: 119.29.29.29\r\n"));
    QVERIFY(request.contains("Connection: close\r\n\r\n"));
    // 防请求行注入。
    QVERIFY(net::cdn::buildHttpDnsRequest(QStringLiteral("1.2.3.4 HTTP/1.1")).isEmpty());
    QVERIFY(net::cdn::buildHttpDnsRequest(QString()).isEmpty());

    const QByteArray body =
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\n"
        "180.163.117.194;117.68.54.99;180.163.117.194;;not-an-ip;::1";
    const QStringList parsed = net::cdn::parseHttpDnsAddresses(body);
    QCOMPARE(parsed, QStringList({ QStringLiteral("180.163.117.194"),
                                   QStringLiteral("117.68.54.99") }));
    QVERIFY(net::cdn::parseHttpDnsAddresses(QByteArray()).isEmpty());
}

void CdnTest::cdnDnsQueryForRegionSwitchesMode()
{
    const net::CdnDnsQuery ecs = net::cdnDnsQueryForRegion(
        QStringLiteral("beijing"), QString::fromLatin1(net::kCdnDnsModeEcs));
    QCOMPARE(ecs.mode, QLatin1String(net::kCdnDnsModeEcs));
    QCOMPARE(ecs.subnets.size(), 3);
    QVERIFY(ecs.clientIps.isEmpty());
    QCOMPARE(ecs.servers, net::cdnDnsServers());

    const net::CdnDnsQuery http = net::cdnDnsQueryForRegion(
        QStringLiteral("beijing"), QString::fromLatin1(net::kCdnDnsModeHttpDns));
    QCOMPARE(http.mode, QLatin1String(net::kCdnDnsModeHttpDns));
    QCOMPARE(http.clientIps.size(), 3);
    QVERIFY(http.subnets.isEmpty());
    QCOMPARE(http.servers, net::cdnDnsServers());

    // 空 mode 默认 ECS。
    const net::CdnDnsQuery def = net::cdnDnsQueryForRegion(QStringLiteral("beijing"), QString());
    QCOMPARE(def.mode, QLatin1String(net::kCdnDnsModeEcs));
    QCOMPARE(def.subnets, ecs.subnets);

    // 已移除的海外组与未知 key 均无目标，直接回调空结果。
    const net::CdnDnsQuery overseas = net::cdnDnsQueryForRegion(QStringLiteral("overseas"), QString());
    QVERIFY(overseas.servers.isEmpty());
    QVERIFY(overseas.subnets.isEmpty());
    QVERIFY(overseas.clientIps.isEmpty());
    const net::CdnDnsQuery unknown = net::cdnDnsQueryForRegion(
        QStringLiteral("__nope__"), QString::fromLatin1(net::kCdnDnsModeHttpDns));
    QVERIFY(unknown.servers.isEmpty());
    QVERIFY(unknown.clientIps.isEmpty());
}

void CdnTest::httpDnsResponseCompleteness()
{
    QStringList ips;
    const QByteArray okLength = "HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\n"
                                "1.2.3.4;5.6.7.8;1.2.3.4";
    QVERIFY(net::cdn::parseHttpDnsResponse(okLength, false, ips));
    QCOMPARE(ips, QStringList({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") }));
    QVERIFY(!net::cdn::parseHttpDnsResponse(
        "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n1.2.3.4", true, ips));
    QVERIFY(!net::cdn::parseHttpDnsResponse(
        "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 7\r\n\r\n1.2.3.4", true, ips));
    const QByteArray chunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                               "7\r\n1.2.3.4\r\n8\r\n;5.6.7.8\r\n0\r\n\r\n";
    QVERIFY(net::cdn::parseHttpDnsResponse(chunked, false, ips));
    QCOMPARE(ips, QStringList({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") }));
    QVERIFY(!net::cdn::parseHttpDnsResponse(
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n7\r\n1.2.3.4\r\n", true, ips));

    // 注入本地假 HTTPDNS 端点：验证连接拒绝、非 2xx、chunked 与超限的收口计数。
    auto runCase = [&](const QByteArray &reply, bool listen,
                       const QStringList &expectedIps, const QString &expectedLog) {
        QTcpServer server;
        quint16 port = 1;
        if (listen) {
            QVERIFY(server.listen(QHostAddress::LocalHost, 0));
            port = server.serverPort();
        }
        core::LogBus log;
        QString lastLog;
        connect(&log, &core::LogBus::messageLogged, this,
                [&](const QDateTime &, const QString &msg) {
                    if (msg.contains(QStringLiteral("CDN DNS 解析"))) {
                        lastLog = msg;
                    }
                });
        net::cdn::DnsResolver resolver(&log, {}, 1500);
        resolver.setHttpDnsEndpointForTest(QStringLiteral("127.0.0.1"), port);
        QStringList collected;
        int callbacks = 0;
        net::CdnDnsQuery query;
        query.mode = QString::fromLatin1(net::kCdnDnsModeHttpDns);
        query.clientIps = { QStringLiteral("1.2.3.4") };
        resolver.start([&](const QStringList &addresses) {
            collected = addresses;
            ++callbacks;
        }, query);
        if (listen) {
            QVERIFY(waitFor([&]() { return server.hasPendingConnections(); }));
            QTcpSocket *peer = server.nextPendingConnection();
            QVERIFY(peer != nullptr);
            peer->write(reply);
            peer->flush();
            // 给客户端一个事件循环批次读完响应再 FIN，避免回环 TCP 直接 RST。
            QTimer::singleShot(20, peer, [peer]() { peer->disconnectFromHost(); });
        }
        QVERIFY(waitFor([&]() { return callbacks == 1; }, 3000));
        QCOMPARE(collected, expectedIps);
        QVERIFY2(lastLog.contains(QStringLiteral("HTTPDNS")), qPrintable(lastLog));
        QVERIFY2(lastLog.contains(expectedLog), qPrintable(lastLog));
    };

    // 连接不可达（REJECT 或超时丢弃）都必须计入「无应答」而非「应答」；
    // 两者区别只在失败细分计数（REJECT 记失败 1、超时丢弃记失败 0）。
    runCase(QByteArray(), false, QStringList(),
            QStringLiteral("发出 1 条查询，应答 0 / 无应答 1，得到 0 条地址记录"));
    runCase(chunked, true, QStringList({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") }),
            QStringLiteral("发出 1 条查询，应答 1 / 无应答 0，得到 2 条地址记录（A/AAAA，失败 0）"));
    runCase("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 7\r\n\r\n1.2.3.4", true,
            QStringList(),
            QStringLiteral("发出 1 条查询，应答 0 / 无应答 1，得到 0 条地址记录（A/AAAA，失败 1）"));
    const QByteArray oversized = QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 70000\r\n\r\n")
                                 + QByteArray(70000, 'x');
    runCase(oversized, true, QStringList(),
            QStringLiteral("发出 1 条查询，应答 0 / 无应答 1，得到 0 条地址记录（A/AAAA，失败 1）"));
}

// 配置变化（节点列表）不得重启子进程：应通过 stdin 管道下发 SET 命令；
// 只有端口变化才需要重启（要重新 listen）。
void CdnTest::controllerAppliesConfigOverPipeWithoutRestartingChild()
{
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr,
                                    QCoreApplication::applicationFilePath());
    FakeProcess *fake = nullptr;
    controller.setProcessFactory([&](QObject *parent) {
        fake = new FakeProcess(parent);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
    });
    // 假进程要表现为 Running，Controller 才会认为子进程在运行（isRunning）。
    int terminateCalls = 0;
    net::cdn::Controller::ProcessLifecycle lifecycle;
    lifecycle.state = [](QProcess *) { return QProcess::Running; };
    lifecycle.terminate = [&terminateCalls](QProcess *) { ++terminateCalls; };
    lifecycle.kill = [](QProcess *) {};
    lifecycle.exitStatus = [](QProcess *) { return QProcess::NormalExit; };
    lifecycle.exitCode = [](QProcess *) { return 0; };
    controller.setProcessLifecycleForTest(lifecycle);
    QByteArray sent;
    controller.setConfigSenderForTest([&sent](QProcess *, const QByteArray &data) {
        sent += data;
    });

    net::cdn::Config config;
    config.enabled = true;
    config.port = 9123;
    config.addresses = { QStringLiteral("1.2.3.4") };
    controller.apply(config);
    QVERIFY(controller.isRunning());

    // 节点变化、端口不变 → 管道热更新，不重启子进程。
    config.addresses = { QStringLiteral("5.6.7.8") };
    controller.apply(config);
    QCOMPARE(terminateCalls, 0);
    QCOMPARE(fake->killCalls(), 0);
    QCOMPARE(sent, QByteArray("SET 9123 5.6.7.8\n"));
    QVERIFY(controller.isRunning());

    // 端口变化 → 必须重启（助手要重新 listen 新端口）。
    config.port = 9124;
    controller.apply(config);
    QVERIFY2(terminateCalls >= 1, "端口变化必须重启子进程（要重新 listen）");
}

// M-7：READY 握手与子进程异常退出都要通知状态观察者——这是配置应用
// 「Applied / StartFailed」终态的唯一事实来源。
void CdnTest::controllerStateNotifierReportsReadyThenExit()
{
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr, QCoreApplication::applicationFilePath());
    installFakeLifecycle(controller);
    controller.setStdoutReader(readyTextFor);
    controller.setStartTimeoutMs(30000);
    QList<QPair<bool, QString>> events;
    controller.setStateNotifier([&events](bool ready, const QString &detail) {
        events.append({ready, detail});
    });

    FakeProcess *fake = nullptr;
    controller.setProcessFactory([&](QObject *parent) {
        fake = new FakeProcess(parent);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
    });

    net::cdn::Config config;
    config.enabled = true;
    config.port = 9123;
    config.addresses = { QStringLiteral("5.6.7.8") };
    controller.apply(config);
    QVERIFY(waitFor([&]() { return fake != nullptr; }));
    // READY 握手 → notify(true)。
    fake->fireReadyRead();
    QVERIFY(waitFor([&]() { return events.size() == 1; }));
    QVERIFY(events.at(0).first);
    QVERIFY2(events.at(0).second.isEmpty(), "READY 通知不带失败原因");

    // 子进程异常退出 → notify(false) 且带原因。
    fake->fireFinished(2, QProcess::CrashExit);
    QVERIFY(waitFor([&]() { return events.size() == 2; }));
    QVERIFY2(!events.at(1).first, "异常退出必须上报失败");
    QVERIFY(!events.at(1).second.isEmpty());
}

// M-7：就绪握手超时（started 到达但 READY 一直不来）是 StartFailed 事实。
void CdnTest::controllerStateNotifierReportsStartTimeout()
{
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr, QCoreApplication::applicationFilePath());
    installFakeLifecycle(controller);
    controller.setStartTimeoutMs(60);
    QList<QPair<bool, QString>> events;
    controller.setStateNotifier([&events](bool ready, const QString &detail) {
        events.append({ready, detail});
    });

    FakeProcess *fake = nullptr;
    controller.setProcessFactory([&](QObject *parent) {
        fake = new FakeProcess(parent);
        return static_cast<QProcess *>(fake);
    });
    controller.setProcessStarter([](QProcess *process, const QString &, const QStringList &) {
        static_cast<FakeProcess *>(process)->fireStarted();
    });

    net::cdn::Config config;
    config.enabled = true;
    config.port = 9123;
    config.addresses = { QStringLiteral("5.6.7.8") };
    controller.apply(config);
    QVERIFY(waitFor([&]() {
        return events.size() == 1 && !events.at(0).first;
    }, 4000));
    QVERIFY2(events.at(0).second.contains(QStringLiteral("启动超时")),
             qPrintable(events.at(0).second));
}

// M-7：FailedToStart（助手拉不起来）也要通知观察者。
void CdnTest::controllerStateNotifierReportsFailedToStart()
{
    net::cdn::Runtime runtime;
    net::cdn::Controller controller(runtime, nullptr, QCoreApplication::applicationFilePath());
    installFakeLifecycle(controller);
    QList<QPair<bool, QString>> events;
    controller.setStateNotifier([&events](bool ready, const QString &detail) {
        events.append({ready, detail});
    });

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
    config.addresses = { QStringLiteral("5.6.7.8") };
    controller.apply(config);
    QVERIFY(waitFor([&]() {
        return events.size() == 1 && !events.at(0).first;
    }, 4000));
    QVERIFY2(events.at(0).second.contains(QStringLiteral("异常")),
             qPrintable(events.at(0).second));
}

// 助手侧：管道下发的地址热更新立即生效，新连接使用新节点，且不重启监听。
void CdnTest::connectProxyAppliesNewAddressesWithoutRestart()
{
    net::cdn::ConnectProxy proxy;
    QVERIFY(proxy.start(0, QStringList({ QStringLiteral("127.0.0.1") }), 443));
    const quint16 proxyPort = proxy.serverPort();
    QCOMPARE(proxy.applyConfig(proxyPort, QStringList({ QStringLiteral("127.0.0.2") })),
             proxyPort);
    QCOMPARE(proxy.serverPort(), proxyPort);

    // 新节点上没有服务：CONNECT 应当 502，而不是继续用旧节点。
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, proxyPort);
    QElapsedTimer timer;
    timer.start();
    while (client.state() != QAbstractSocket::ConnectedState && timer.elapsed() < 3000) {
        QTest::qWait(10);
    }
    QVERIFY(client.state() == QAbstractSocket::ConnectedState);
    client.write("CONNECT kyfw.12306.cn:443 HTTP/1.1\r\n\r\n");
    QByteArray buffer;
    timer.restart();
    while (!buffer.contains("502") && timer.elapsed() < 5000) {
        QTest::qWait(10);
        buffer += client.readAll();
    }
    QVERIFY2(buffer.contains("502 Bad Gateway"), qPrintable(buffer));
}

// M-4：HTTPDNS 服务端返回完整响应后保持连接（keep-alive / 忽略
// Connection: close）：解析器必须在收到完整响应时就收口，不能等到硬超时
// 把已收齐的地址当「无应答」丢掉。
void CdnTest::httpDnsCompleteResponseWithoutCloseIsAccepted()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&server, &QTcpServer::newConnection, [&server]() {
        QTcpSocket *socket = server.nextPendingConnection();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
                      "Content-Length: 15\r\n\r\n1.2.3.4;5.6.7.8");
        socket->flush();
        // 故意不关闭连接。
    });

    net::cdn::DnsResolver resolver(nullptr, {}, 3000);
    resolver.setHttpDnsEndpointForTest(QStringLiteral("127.0.0.1"), server.serverPort());

    net::CdnDnsQuery query;
    query.mode = QString::fromLatin1(net::kCdnDnsModeHttpDns);
    query.clientIps = QStringList({ QStringLiteral("219.141.136.50") });
    QStringList got;
    bool done = false;
    resolver.start([&](const QStringList &addresses) {
        got = addresses;
        done = true;
    }, query);

    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < 2500) {
        QTest::qWait(10);
    }
    QVERIFY2(done, "完整响应但连接不关闭时也必须收口");
    QCOMPARE(got, QStringList({ QStringLiteral("1.2.3.4"), QStringLiteral("5.6.7.8") }));
}

// H-1：上游写完立即 FIN（正常关闭）时，客户端必须收到全部字节。
// 旧实现把 RemoteHostClosedError 当错误 cleanup() → abort()，写缓冲被丢弃，
// 响应被截断（本地复现：15/15 全部丢 0 字节）。
void CdnTest::connectProxyForwardsAllBytesWhenUpstreamClosesImmediately()
{
    QTcpServer upstream;
    QVERIFY(upstream.listen(QHostAddress::LocalHost, 0));
    const quint16 upstreamPort = upstream.serverPort();
    const QByteArray payload(100000, 'A');
    QObject::connect(&upstream, &QTcpServer::newConnection, [&upstream, payload]() {
        QTcpSocket *socket = upstream.nextPendingConnection();
        socket->write(payload);
        // 写完立刻半关闭：数据段与 FIN 背靠背到达，正是被截断的触发条件。
        socket->disconnectFromHost();
    });

    net::cdn::ConnectProxy proxy;
    QVERIFY(proxy.start(0, QStringList({ QStringLiteral("127.0.0.1") }), upstreamPort));
    QVERIFY(proxy.serverPort() != 0);

    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, proxy.serverPort());
    // 代理与客户端同进程：必须让事件循环转起来，代理才会接受连接/转发。
    QElapsedTimer timer;
    timer.start();
    while (client.state() != QAbstractSocket::ConnectedState && timer.elapsed() < 3000) {
        QTest::qWait(10);
    }
    QVERIFY(client.state() == QAbstractSocket::ConnectedState);
    const QByteArray authority = QByteArray("kyfw.12306.cn:") + QByteArray::number(upstreamPort);
    client.write("CONNECT " + authority + " HTTP/1.1\r\n\r\n");

    QByteArray buffer;
    timer.restart();
    while (!buffer.contains("\r\n\r\n") && timer.elapsed() < 3000) {
        QTest::qWait(10);
        buffer += client.readAll();
    }
    QVERIFY2(buffer.startsWith("HTTP/1.1 200"), qPrintable(buffer));
    // 读响应头时可能连带读到负载字节（同一 TCP 段），要把余下的部分还给负载缓冲。
    const int headerEndIndex = buffer.indexOf("\r\n\r\n");
    QByteArray received = buffer.mid(headerEndIndex + 4);
    buffer = buffer.left(headerEndIndex + 4);

    timer.restart();
    while (received.size() < payload.size() && timer.elapsed() < 5000) {
        QTest::qWait(10);
        received += client.readAll();
    }
    received += client.readAll();
    QCOMPARE(received.size(), payload.size());
    QCOMPARE(received, payload);
}

// H-1：客户端方向同样不能截断——客户端发完请求立即关闭时，
// 上游必须收到完整请求体（旧实现 abort() 丢弃代理写缓冲）。
void CdnTest::connectProxyForwardsClientPayloadBeforeClientClose()
{
    QTcpServer upstream;
    QVERIFY(upstream.listen(QHostAddress::LocalHost, 0));
    const quint16 upstreamPort = upstream.serverPort();
    const QByteArray request(40000, 'R');
    QByteArray receivedByUpstream;
    QObject::connect(&upstream, &QTcpServer::newConnection, [&upstream, &receivedByUpstream]() {
        QTcpSocket *socket = upstream.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [socket, &receivedByUpstream]() {
                             receivedByUpstream += socket->readAll();
                         });
    });

    net::cdn::ConnectProxy proxy;
    QVERIFY(proxy.start(0, QStringList({ QStringLiteral("127.0.0.1") }), upstreamPort));

    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, proxy.serverPort());
    QElapsedTimer timer;
    timer.start();
    while (client.state() != QAbstractSocket::ConnectedState && timer.elapsed() < 3000) {
        QTest::qWait(10);
    }
    QVERIFY(client.state() == QAbstractSocket::ConnectedState);
    const QByteArray authority = QByteArray("kyfw.12306.cn:") + QByteArray::number(upstreamPort);
    client.write("CONNECT " + authority + " HTTP/1.1\r\n\r\n" + request);
    // 客户端立刻半关闭：代理必须把已收到的请求体转发给上游，而不是 abort 丢弃。
    client.disconnectFromHost();

    timer.restart();
    while (receivedByUpstream.size() < request.size() && timer.elapsed() < 5000) {
        QTest::qWait(10);
    }
    QCOMPARE(receivedByUpstream.size(), request.size());
    QCOMPARE(receivedByUpstream, request);
}

// #44：QHttpSocketEngine 要等代理回 200 后才发 TLS ClientHello；客户端数据
// 在 200 之后到达时必须被 Connected 分支读取并转发（旧实现只转发已清空的 pending）。
void CdnTest::connectProxyForwardsClientDataAfterTunnelEstablished()
{
    QTcpServer upstream;
    QVERIFY(upstream.listen(QHostAddress::LocalHost, 0));
    const quint16 upstreamPort = upstream.serverPort();
    QByteArray receivedByUpstream;
    QObject::connect(&upstream, &QTcpServer::newConnection, [&upstream, &receivedByUpstream]() {
        QTcpSocket *socket = upstream.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [socket, &receivedByUpstream]() {
                             receivedByUpstream += socket->readAll();
                         });
    });

    net::cdn::ConnectProxy proxy;
    QVERIFY(proxy.start(0, QStringList({ QStringLiteral("127.0.0.1") }), upstreamPort));

    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, proxy.serverPort());
    QElapsedTimer timer;
    timer.start();
    while (client.state() != QAbstractSocket::ConnectedState && timer.elapsed() < 3000) {
        QTest::qWait(10);
    }
    QVERIFY(client.state() == QAbstractSocket::ConnectedState);
    const QByteArray authority = QByteArray("kyfw.12306.cn:") + QByteArray::number(upstreamPort);
    client.write("CONNECT " + authority + " HTTP/1.1\r\n\r\n");

    QByteArray response;
    timer.restart();
    while (!response.contains("\r\n\r\n") && timer.elapsed() < 3000) {
        QTest::qWait(10);
        response += client.readAll();
    }
    QVERIFY2(response.startsWith("HTTP/1.1 200"), qPrintable(response));

    // 模拟 TLS ClientHello 与后续应用数据：全部在 200 回包之后分块到达。
    const QByteArray firstChunk("CLIENT-HELLO-AFTER-200");
    const QByteArray secondChunk(20000, 'T');
    client.write(firstChunk);
    client.flush();
    QTest::qWait(30);
    client.write(secondChunk);
    client.flush();

    const QByteArray expected = firstChunk + secondChunk;
    timer.restart();
    while (receivedByUpstream.size() < expected.size() && timer.elapsed() < 5000) {
        QTest::qWait(10);
    }
    QCOMPARE(receivedByUpstream, expected);
}

// 非目标域名的 CONNECT 必须被拒（403），隧道不建立。
void CdnTest::connectProxyRejectsNonTargetAuthority()
{
    QTcpServer upstream;
    QVERIFY(upstream.listen(QHostAddress::LocalHost, 0));
    net::cdn::ConnectProxy proxy;
    QVERIFY(proxy.start(0, QStringList({ QStringLiteral("127.0.0.1") }), upstream.serverPort()));

    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, proxy.serverPort());
    QElapsedTimer timer;
    timer.start();
    while (client.state() != QAbstractSocket::ConnectedState && timer.elapsed() < 3000) {
        QTest::qWait(10);
    }
    QVERIFY(client.state() == QAbstractSocket::ConnectedState);
    client.write("CONNECT example.com:443 HTTP/1.1\r\n\r\n");

    QByteArray buffer;
    timer.restart();
    while (!buffer.contains("403") && timer.elapsed() < 3000) {
        QTest::qWait(10);
        buffer += client.readAll();
    }
    QVERIFY2(buffer.contains("403 Forbidden"), qPrintable(buffer));
}

QTEST_MAIN(CdnTest)
#include "tst_cdn.moc"
