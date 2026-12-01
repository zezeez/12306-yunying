#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QSettings>
#include <QTemporaryDir>

#include "core/net/http_reply.h"
#include "core/log/log_bus.h"
#include "net/netevents.h"
#include "net/networkstack.h"
#include "net/networkexecutor.h"

// netlib 的第一批单元测试。
//
// 之前 tests 只链接 corelib，net 层的 4800 多行代码完全靠真实 12306 回归。
// 这里先把"纯判定"（响应分类、重定向地址解析）和"关停顺序"拉进自动化：
// 前者是 S2/S4 的核心逻辑，后者是 S6 那个"靠未声明行为才能工作"的析构顺序。
class TestNet : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void retryableTransportErrors_data();
    void retryableTransportErrors();

    void redirectStatuses_data();
    void redirectStatuses();

    void jsonContentTypes_data();
    void jsonContentTypes();

    void resolveRedirectUrl_data();
    void resolveRedirectUrl();

    void classifyReply_data();
    void classifyReply();

    void replyKindNamesAreStable();

    void networkStackShutdownIsIdempotent();
    void networkStackExposesNarrowDependencies();
    void networkStackIgnoresPostAfterShutdown();
};

void TestNet::initTestCase()
{
    // 让 QSettings 落到临时 ini 而不是用户注册表：NetworkStack 构造时经
    // AppConfig/ConfigStore 读写配置，测试不该污染真实安装。
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.path();
    dir.setAutoRemove(false);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, path);
    QCoreApplication::setOrganizationName(QStringLiteral("yuny-test"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_net"));
}

void TestNet::retryableTransportErrors_data()
{
    QTest::addColumn<int>("error");
    QTest::addColumn<bool>("retryable");

    QTest::newRow("no-error") << int(0) << false;
    QTest::newRow("unknown-network") << int(1) << true;   // 断网常见
    QTest::newRow("connection-refused") << int(2) << false;
    QTest::newRow("host-not-found") << int(3) << true;
    QTest::newRow("timeout") << int(4) << true;
    QTest::newRow("ssl-handshake") << int(6) << false;
    QTest::newRow("operation-canceled") << int(5) << false;
}

void TestNet::retryableTransportErrors()
{
    QFETCH(int, error);
    QFETCH(bool, retryable);
    QCOMPARE(core::isRetryableTransportError(error), retryable);
}

void TestNet::redirectStatuses_data()
{
    QTest::addColumn<int>("status");
    QTest::addColumn<bool>("redirect");

    QTest::newRow("200") << 200 << false;
    QTest::newRow("300") << 300 << true;
    QTest::newRow("301") << 301 << true;
    QTest::newRow("302") << 302 << true;
    QTest::newRow("303") << 303 << true;
    QTest::newRow("304-not-modified") << 304 << false;  // 缓存语义，不是跳转
    QTest::newRow("307") << 307 << true;
    QTest::newRow("308") << 308 << true;
    QTest::newRow("404") << 404 << false;
    QTest::newRow("500") << 500 << false;
}

void TestNet::redirectStatuses()
{
    QFETCH(int, status);
    QFETCH(bool, redirect);
    QCOMPARE(core::isRedirectStatus(status), redirect);
}

void TestNet::jsonContentTypes_data()
{
    QTest::addColumn<QByteArray>("contentType");
    QTest::addColumn<bool>("isJson");

    QTest::newRow("plain") << QByteArray("application/json") << true;
    QTest::newRow("with-charset") << QByteArray("application/json; charset=utf-8") << true;
    QTest::newRow("upper-case") << QByteArray("Application/JSON") << true;
    QTest::newRow("text-json") << QByteArray("text/json") << true;
    QTest::newRow("vendor-json") << QByteArray("application/vnd.api+json") << true;
    QTest::newRow("html") << QByteArray("text/html; charset=utf-8") << false;
    QTest::newRow("empty") << QByteArray() << false;
    QTest::newRow("text-plain") << QByteArray("text/plain") << false;
}

void TestNet::jsonContentTypes()
{
    QFETCH(QByteArray, contentType);
    QFETCH(bool, isJson);
    QCOMPARE(core::isJsonContentType(contentType), isJson);
}

void TestNet::resolveRedirectUrl_data()
{
    QTest::addColumn<QString>("requestUrl");
    QTest::addColumn<QString>("location");
    QTest::addColumn<QString>("expected");

    QTest::newRow("absolute")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/init")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/checkUser")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/checkUser");
    QTest::newRow("absolute-path")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/init")
        << QStringLiteral("/otn/index/init")
        << QStringLiteral("https://kyfw.12306.cn/otn/index/init");
    QTest::newRow("relative-path")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/init")
        << QStringLiteral("checkUser")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/checkUser");
    QTest::newRow("trailing-space")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/init")
        << QStringLiteral("  /otn/x  ")
        << QStringLiteral("https://kyfw.12306.cn/otn/x");
    QTest::newRow("empty-location")
        << QStringLiteral("https://kyfw.12306.cn/otn/login/init")
        << QString()
        << QString();
}

void TestNet::resolveRedirectUrl()
{
    QFETCH(QString, requestUrl);
    QFETCH(QString, location);
    QFETCH(QString, expected);
    const QUrl resolved = core::resolveRedirectUrl(QUrl(requestUrl), location);
    QCOMPARE(resolved.toString(), expected);
}

void TestNet::classifyReply_data()
{
    QTest::addColumn<int>("networkError");
    QTest::addColumn<int>("httpStatus");
    QTest::addColumn<QByteArray>("contentType");
    QTest::addColumn<bool>("hasRedirect");
    QTest::addColumn<int>("expectedKind");

    QTest::newRow("ok") << 0 << 200 << QByteArray("application/json") << false
                        << int(core::ReplyKind::Ok);
    QTest::newRow("transport-wins-over-status") << 3 << 200 << QByteArray("application/json") << false
                                                << int(core::ReplyKind::TransportError);
    QTest::newRow("redirect") << 0 << 302 << QByteArray("text/html") << true
                              << int(core::ReplyKind::Redirect);
    QTest::newRow("redirect-without-target") << 0 << 302 << QByteArray() << false
                                             << int(core::ReplyKind::RedirectLimit);
    QTest::newRow("404") << 0 << 404 << QByteArray("text/html") << false
                         << int(core::ReplyKind::HttpStatusError);
    QTest::newRow("500") << 0 << 500 << QByteArray("application/json") << false
                         << int(core::ReplyKind::HttpStatusError);
    QTest::newRow("html-200") << 0 << 200 << QByteArray("text/html") << false
                              << int(core::ReplyKind::NotJson);
    QTest::newRow("204") << 0 << 204 << QByteArray() << false
                         << int(core::ReplyKind::NotJson);
}

void TestNet::classifyReply()
{
    QFETCH(int, networkError);
    QFETCH(int, httpStatus);
    QFETCH(QByteArray, contentType);
    QFETCH(bool, hasRedirect);
    QFETCH(int, expectedKind);

    core::ReplyFacts facts;
    facts.networkError = networkError;
    facts.httpStatus = httpStatus;
    facts.contentType = contentType;
    facts.hasRedirectTarget = hasRedirect;
    QCOMPARE(int(core::classifyReply(facts)), expectedKind);
}

void TestNet::replyKindNamesAreStable()
{
    // 名字会进日志，测试锁住它们，避免以后重命名把日志检索规则悄悄改掉。
    QCOMPARE(QString::fromLatin1(core::replyKindName(core::ReplyKind::Ok)), QStringLiteral("ok"));
    QCOMPARE(QString::fromLatin1(core::replyKindName(core::ReplyKind::TransportError)),
             QStringLiteral("transport-error"));
    QCOMPARE(QString::fromLatin1(core::replyKindName(core::ReplyKind::RedirectLimit)),
             QStringLiteral("redirect-limit"));
    QCOMPARE(QString::fromLatin1(core::replyKindName(core::ReplyKind::NotJson)),
             QStringLiteral("not-json"));
}

void TestNet::networkStackShutdownIsIdempotent()
{
    core::LogBus bus;
    net::NetworkStack stack(bus);

    // 构造本身就创建了 5 个协议对象、两个 QNAM 与两个定时器；
    // 重复 shutdown() 必须安全（析构会再调一次）。
    stack.shutdown();
    stack.shutdown();
    QVERIFY(true);
}

void TestNet::networkStackIgnoresPostAfterShutdown()
{
    core::LogBus bus;
    net::NetworkStack stack(bus);
    stack.executor()->markShutdown();

    bool ran = false;
    stack.executor()->post([&ran]() { ran = true; });
    QCoreApplication::processEvents();
    // 关停之后排队的工作单元不能再执行：它们会去踩已经 delete 掉的协议对象。
    QVERIFY(!ran);
}

void TestNet::networkStackExposesNarrowDependencies()
{
    core::LogBus bus;
    net::NetworkStack stack(bus);

    // 组合根对外只给窄接口：界面拿不到 HttpTransport / SessionData / 具体客户端，
    // 也就不可能再绕开接口直接发请求或改会话状态。
    QVERIFY(stack.executor() != nullptr);
    QVERIFY(stack.events() != nullptr);
    QVERIFY(stack.orderFlowService() != nullptr);
    QVERIFY(stack.query() != nullptr);
    QVERIFY(stack.login() != nullptr);
    QVERIFY(stack.pay() != nullptr);
    QVERIFY(stack.support() != nullptr);
    QCOMPARE(stack.orderFlowService(), static_cast<IOrderFlowService *>(stack.orderFlowService()));
}

QTEST_MAIN(TestNet)
#include "tst_net.moc"
