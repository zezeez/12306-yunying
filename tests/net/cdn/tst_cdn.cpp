#include <QtTest/QtTest>

#include <QEventLoop>
#include <QNetworkProxy>
#include <QNetworkProxyQuery>
#include <QTimer>

#include "net/cdn/cdnprobe.h"
#include "net/cdn/cdnproxy.h"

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

QTEST_MAIN(CdnTest)
#include "tst_cdn.moc"
