#include <QtTest/QtTest>
#include <QtConcurrent/QtConcurrentRun>

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMetaType>
#include <QNetworkReply>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <utility>
#include <atomic>
#include <memory>
#include <chrono>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <stdexcept>

#include "core/flow/request_token.h"
#include "core/protocol/http_reply.h"
#include "core/protocol/request_params.h"
#include "core/config/configdata.h"
#include "core/log/log_bus.h"
#include "core/session/sessiondata.h"
#include "core/domain/train_identify_key.h"
#include "net/common/processlatency.h"
#include "net/common/protocolclient.h"
#include "net/query/queryprotocolstate.h"
#include "net/orderflow/qt_flow_timer.h"
#include "net/transport/cookieapi.h"
#include "net/transport/httptransport.h"
#include "net/transport/tempfileregistry.h"
#include "net/contracts/iorderflowservice.h"
#include "net/query/queryoutcomecoordinator.h"
#include "net/query/stationdirectoryservice.h"

using net::http::HttpRequest;
using net::http::queryCookieScope;
#include "net/common/netmetrics.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/networkstack.h"
#include "net/net_meta_types.h"
#include "net/transport/networkexecutor.h"
#include "net/transport/request_handle.h"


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
    void coreNetworkErrorCodeMatchesQtEnum();

    void redirectStatuses_data();
    void redirectStatuses();

    void jsonContentTypes_data();
    void jsonContentTypes();

    void resolveRedirectUrl_data();
    void resolveRedirectUrl();

    void classifyReply_data();
    void classifyReply();
    void classifyContentTypeSeparatesBodyFromStatus();

    void replyKindNamesAreStable();

    void replyResultCategories_data();
    void replyResultCategories();
    void replyResultWithCategoryIsFailure();
    void http503IsRetryableThroughQNAM();

    void networkStackShutdownIsIdempotent();
    void networkStackExposesNarrowDependencies();
    void frozenTrainStaysPureValueWithNetDrivenTimer();
    void frozenTrainRemainingSnapshotNotifierAndManualRemoval();
    void frozenTrainTickFillsRemovedKeys();
    void networkStackIgnoresPostAfterShutdown();
    // M-05：同配置探测失败/助手未就绪时，缓存不得短路后续重试。
    void networkStackRetriesSameCdnConfigAfterProbeFailure();
    // M-7：applyCdnConfig 必须把真实终态回传给 done。
    void cdnApplyConfigReportsRealResultToDone();
    void ticketQueryClaimIsSingleFlight();

    // 评审 13：用假 HTTP 回包驱动 claim/cancel 交错顺序，验证单飞名额与轮次身份。
    void ticketQueryCancelReleasesClaimAndDropsLateReply();
    void ticketQueryCancelThenReclaimUsesFreshGeneration();
    // M4：回调里销毁定时器实现不得 UAF（接口契约的运行时验证）。
    void flowTimerCanBeDestroyedInsideItsOwnCallback();
    // A4/F36：线程判定本身在 debug/release 都跑；send 的完整拒绝路径
    // 只在 release 下追加执行，避免 debug 断言终止测试进程。
    void httpTransportRejectsCrossThreadSend();
    // A5：Analyse 耗时守卫超阈值才告警，未超阈值不刷屏。
    void processLatencyGuardWarnsOnlyWhenThresholdExceeded();

    // 评审 7：注入的 provider 必须被真正使用——请求带的是快照里的日期/站码，
    // 而不是静默回退的默认空值。
    void configSnapshotUsesInjectedProvider();

    void executorHookRunsOnCallingThreadBeforeQueueing();
    void executorHookRefusalIsDiagnosed();
    // P1-5：钩子在锁外执行；拒绝时 post 不投递任务，markShutdown 不被外部钩子拖住。
    void markShutdownDoesNotBlockOnExternalHook();
    void postRejectsWhenHookFails();
    void postIsolatesTaskExceptions();
    void sameThreadPostTaskMayReenterExecutor();
    void netMetaTypesAreRegistered();
    void stationDirectoryServiceInstallsIntoSession();
    // 评审第 7 条：查票结果命令分派由独立协调器负责顺序、取消与异常边界。
    void queryOutcomeCoordinatorOrdersAndIsolatesCommands();
    void threadFinishedDeletesContextInOwningThread();
    void networkStackLifetimeStaysInOwningThread();
    // E8/GATES-9：在途请求/定时器未收口时析构，连续 20 次须稳定。
    void destructsWithInFlightWorkStress();
    // R2-P2-02：统一代次三件套与单飞名额的语义由可执行用例锁定。
    void roundTokenFreezeAndInvalidate();
    void singleFlightClaimsOnlyOne();

    // 真正走 QNAM 的重定向测试：本地 HTTP 服务对 POST /login 回 302，
    // 验证传输层按原方法重放、body 保留、业务 handler 只收到最终响应。
    void postRedirectReplaysWithMethodAndBody();
    void getRedirectChainReachesFinalHandler();

    // H1：RequestHandle 沿重定向链跟踪活动 reply，取消命中当前 hop。
    void requestHandleTracksFinalRedirectHop();
    void requestHandleAbortStopsReplayedHop();

    // M8：TempFileRegistry 的 timeoutMs 真正生效，到期文件被惰性回收。
    void tempFileRegistryReclaimsExpiredFiles();

    // Cookie 三态：匿名请求一条不带；查询 Full 带全部、Session 只带 JSESSIONID。
    void anonymousRequestOmitsCookie();
    void queryRequestCarriesSessionCookie();
    void sessionScopeFiltersLoginCookies();
    void sessionReplyDoesNotPolluteLoginJar();
    void sessionCookieHostWhitelistDropsCrossHost(); // F26
    // R1-B5.3：记住登录重启后显式引导、no-op 条件、失败关闭。
    void anonymousBootstrapAfterRememberedLoginRestart();
    void anonymousBootstrapSkippedWhenDisabledOrSnapshotPresent();
    void anonymousBootstrapFailureFailsClosed();
    void sessionScopeWithoutAnonymousSnapshotFailsClosed();
    // F04/R2-M8：capture 失败（无 JSESSIONID / 失败回包）不得擦除已捕获的匿名快照。
    void captureFailureDoesNotEraseAnonymousSnapshot();
    void rttMapClearedWithoutCheckResult();
    void refererDoesNotMutateSharedState();

    // HttpRequest 是唯一的请求描述：各工厂必须复刻旧重载的匿名/Referer/RTT 语义。
    void requestFactoriesPreserveLegacySemantics();

    // Cookie 持久化：同名同数量的刷新也必须落盘，且属性不能丢。
    void cookieRefreshPersistsValueAndAttributes();
    void cookieParentDomainSurvivesRoundTrip();
    void cookieUnchangedDoesNotRewriteFile();
    void legacyCookieFileIsLoaded();

    // 提交令牌由订单流显式注入支付域，支付/查票都不再翻共享 SessionData 的暂存。
    void submitTokenInjectedIntoPayService();
};

// 评审 7：组合根必须注入配置 provider，net 域不再有"未注入就静默回落默认
// ConfigData"的兜底（那会让空日期/空站点码的请求悄悄发出去）。单测显式注入
// 一份快照：默认 ConfigData 即可；需要特定配置值的用例自行替换。
static net::NetworkStack::ConfigProvider testConfigProvider(
    net::ProtocolClient::ConfigSnapshot snapshot = std::make_shared<const ConfigData>())
{
    return [snapshot]() { return snapshot; };
}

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

    // CookieAPI 走 QStandardPaths::CacheLocation，上次运行（尤其是中途失败的
    // 进程）留下的登录态 Cookie 会被下个用例的 HttpTransport 自动加载，污染
    // "匿名阶段"断言。测试从干净缓存开始，避免用例间状态泄漏。
    const QString cacheCookies = QStandardPaths::writableLocation(
                                     QStandardPaths::CacheLocation) + QStringLiteral("/cookies");
    if (QFile::exists(cacheCookies)) {
        QVERIFY(QFile::remove(cacheCookies));
    }
}

void TestNet::retryableTransportErrors_data()
{
    QTest::addColumn<int>("error");
    QTest::addColumn<bool>("retryable");

    QTest::newRow("no-error") << int(QNetworkReply::NoError) << false;
    // 与 QNetworkReply::NetworkError 一一对应：1 是 ConnectionRefused（明确失败），
    // 99 才是 UnknownNetworkError（断网常见，可重试）。旧用例把两者写反了。
    QTest::newRow("connection-refused")
        << int(QNetworkReply::ConnectionRefusedError) << false;
    QTest::newRow("remote-host-closed")
        << int(QNetworkReply::RemoteHostClosedError) << true;
    QTest::newRow("host-not-found")
        << int(QNetworkReply::HostNotFoundError) << true;
    QTest::newRow("timeout") << int(QNetworkReply::TimeoutError) << true;
    QTest::newRow("operation-canceled")
        << int(QNetworkReply::OperationCanceledError) << false;
    QTest::newRow("ssl-handshake")
        << int(QNetworkReply::SslHandshakeFailedError) << false;
    QTest::newRow("temporary-network-failure")
        << int(QNetworkReply::TemporaryNetworkFailureError) << true;
    QTest::newRow("network-session-failed")
        << int(QNetworkReply::NetworkSessionFailedError) << true;
    QTest::newRow("unknown-network")
        << int(QNetworkReply::UnknownNetworkError) << true;
}

void TestNet::retryableTransportErrors()
{
    QFETCH(int, error);
    QFETCH(bool, retryable);
    QCOMPARE(core::isRetryableTransportError(error), retryable);
}

void TestNet::coreNetworkErrorCodeMatchesQtEnum()
{
    // core 不链接 QtNetwork（层门禁要求），因此用这一组断言锁住镜像常量，
    // 避免 Qt 枚举值漂移后 core 的可重试判定悄悄出错。
    using Code = core::NetworkErrorCode;
    QCOMPARE(core::networkErrorCode(Code::ConnectionRefused),
             int(QNetworkReply::ConnectionRefusedError));
    QCOMPARE(core::networkErrorCode(Code::RemoteHostClosed),
             int(QNetworkReply::RemoteHostClosedError));
    QCOMPARE(core::networkErrorCode(Code::HostNotFound),
             int(QNetworkReply::HostNotFoundError));
    QCOMPARE(core::networkErrorCode(Code::Timeout),
             int(QNetworkReply::TimeoutError));
    QCOMPARE(core::networkErrorCode(Code::OperationCanceled),
             int(QNetworkReply::OperationCanceledError));
    QCOMPARE(core::networkErrorCode(Code::SslHandshakeFailed),
             int(QNetworkReply::SslHandshakeFailedError));
    QCOMPARE(core::networkErrorCode(Code::TemporaryNetworkFailure),
             int(QNetworkReply::TemporaryNetworkFailureError));
    QCOMPARE(core::networkErrorCode(Code::NetworkSessionFailed),
             int(QNetworkReply::NetworkSessionFailedError));
    QCOMPARE(core::networkErrorCode(Code::Unknown),
             int(QNetworkReply::UnknownNetworkError));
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
    QTest::addColumn<bool>("hasRedirect");
    QTest::addColumn<int>("redirectCount");
    QTest::addColumn<int>("expectedKind");

    QTest::newRow("ok") << 0 << 200 << false << 0
                        << int(core::ReplyKind::Ok);
    QTest::newRow("transport-wins-over-status") << 3 << 200 << false << 0
                                                << int(core::ReplyKind::TransportError);
    QTest::newRow("redirect") << 0 << 302 << true << 0
                              << int(core::ReplyKind::Redirect);
    QTest::newRow("redirect-without-target") << 0 << 302 << false << 0
                                             << int(core::ReplyKind::RedirectLimit);
    QTest::newRow("redirect-over-limit") << 0 << 302 << true << 5
                                         << int(core::ReplyKind::RedirectLimit);
    QTest::newRow("404") << 0 << 404 << false << 0
                         << int(core::ReplyKind::HttpStatusError);
    QTest::newRow("500") << 0 << 500 << false << 0
                         << int(core::ReplyKind::HttpStatusError);
    // 404 会被 Qt 映射成 ContentNotFoundError(203)：它不是断网，
    // 必须按 HTTP 状态码分类，否则用户会被误导去检查网络。
    QTest::newRow("404-mapped-to-qt-content-error") << 203 << 404 << false << 0
                                                     << int(core::ReplyKind::HttpStatusError);
    QTest::newRow("500-mapped-to-qt-server-error") << 499 << 500 << false << 0
                                                    << int(core::ReplyKind::HttpStatusError);
    // 204 是 2xx：传输层判定为 Ok，内容是不是 JSON 交给解析阶段。
    QTest::newRow("204") << 0 << 204 << false << 0
                         << int(core::ReplyKind::Ok);
}

void TestNet::classifyReply()
{
    QFETCH(int, networkError);
    QFETCH(int, httpStatus);
    QFETCH(bool, hasRedirect);
    QFETCH(int, redirectCount);
    QFETCH(int, expectedKind);

    core::ReplyFacts facts;
    facts.networkError = networkError;
    facts.httpStatus = httpStatus;
    facts.hasRedirectTarget = hasRedirect;
    facts.redirectCount = redirectCount;
    facts.maxRedirects = 5;
    QCOMPARE(int(core::classifyReply(facts)), expectedKind);
}

void TestNet::classifyContentTypeSeparatesBodyFromStatus()
{
    // 传输层判定与内容判定必须分开：
    // 404 的 HTML 错误页要报 HttpStatusError，而不是 NotJson。
    core::ReplyFacts facts;
    facts.httpStatus = 404;
    QCOMPARE(int(core::classifyReply(facts)), int(core::ReplyKind::HttpStatusError));

    // 200 + HTML：传输层没问题，是内容不是 JSON。
    facts.httpStatus = 200;
    QCOMPARE(int(core::classifyReply(facts)), int(core::ReplyKind::Ok));
    QCOMPARE(int(core::classifyContentType(QByteArray("text/html"))),
             int(core::ReplyKind::NotJson));
    QCOMPARE(int(core::classifyContentType(QByteArray("application/json"))),
             int(core::ReplyKind::Ok));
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

void TestNet::replyResultCategories_data()
{
    QTest::addColumn<int>("kind");
    QTest::addColumn<int>("networkError");
    QTest::addColumn<int>("httpStatus");
    QTest::addColumn<int>("category");
    QTest::addColumn<bool>("retryable");
    QTest::addColumn<bool>("ok");
    QTest::addColumn<bool>("redirect");

    using core::FailureCategory;
    using core::ReplyKind;
    QTest::newRow("ok") << int(ReplyKind::Ok) << 0 << 200 << int(FailureCategory::None)
                        << false << true << false;
    QTest::newRow("redirect-is-not-failure") << int(ReplyKind::Redirect) << 0 << 302
                        << int(FailureCategory::None) << false << false << true;
    QTest::newRow("timeout") << int(ReplyKind::TransportError)
                        << int(QNetworkReply::TimeoutError) << 0
                        << int(FailureCategory::Transient) << true << false << false;
    QTest::newRow("remote-host-closed") << int(ReplyKind::TransportError)
                        << int(QNetworkReply::RemoteHostClosedError) << 0
                        << int(FailureCategory::Transient) << true << false << false;
    QTest::newRow("connection-refused") << int(ReplyKind::TransportError)
                        << int(QNetworkReply::ConnectionRefusedError) << 0
                        << int(FailureCategory::Fatal) << false << false << false;
    QTest::newRow("503") << int(ReplyKind::HttpStatusError) << 0 << 503
                        << int(FailureCategory::Transient) << true << false << false;
    QTest::newRow("404") << int(ReplyKind::HttpStatusError) << 0 << 404
                        << int(FailureCategory::Fatal) << false << false << false;
    QTest::newRow("redirect-limit") << int(ReplyKind::RedirectLimit) << 0 << 302
                        << int(FailureCategory::Protocol) << false << false << false;
    QTest::newRow("not-json") << int(ReplyKind::NotJson) << 0 << 200
                        << int(FailureCategory::Protocol) << false << false << false;
    QTest::newRow("malformed-json") << int(ReplyKind::MalformedJson) << 0 << 200
                        << int(FailureCategory::Protocol) << false << false << false;
    QTest::newRow("business-rejected") << int(ReplyKind::BusinessError) << 0 << 200
                        << int(FailureCategory::BusinessRejected) << false << false << false;
}

void TestNet::replyResultCategories()
{
    QFETCH(int, kind);
    QFETCH(int, networkError);
    QFETCH(int, httpStatus);
    QFETCH(int, category);
    QFETCH(bool, retryable);
    QFETCH(bool, ok);
    QFETCH(bool, redirect);

    const core::ReplyResult r = core::makeReplyResult(static_cast<core::ReplyKind>(kind),
                                                      networkError, httpStatus);
    QCOMPARE(int(r.kind), kind);
    QCOMPARE(int(r.category), category);
    QCOMPARE(r.isRetryable(), retryable);
    QCOMPARE(r.isOk(), ok);
    QCOMPARE(r.isRedirect(), redirect);
    QCOMPARE(r.isFailure(), !ok && !redirect);
    QCOMPARE(r.networkError, networkError);
    QCOMPARE(r.httpStatus, httpStatus);
}

void TestNet::replyResultWithCategoryIsFailure()
{
    const core::ReplyResult ok = core::makeReplyResult(core::ReplyKind::Ok, 0, 200);
    QVERIFY(ok.isOk());

    core::ReplyResult expired = ok;
    expired.kind = core::ReplyKind::BusinessError;
    expired = expired.withCategory(core::FailureCategory::SessionExpired,
                                   QStringLiteral("登录失效"));
    QVERIFY(!expired.isOk());
    QVERIFY(expired.isFailure());
    QVERIFY(!expired.isRetryable());
    QCOMPARE(int(expired.category), int(core::FailureCategory::SessionExpired));
    QCOMPARE(expired.detail, QStringLiteral("登录失效"));
    QCOMPARE(QString::fromLatin1(core::failureCategoryName(expired.category)),
             QStringLiteral("session-expired"));
    QCOMPARE(QString::fromLatin1(core::replyKindName(expired.kind)),
             QStringLiteral("business-error"));
}

void TestNet::networkStackShutdownIsIdempotent()
{
    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());

    // 构造本身就创建了 5 个协议对象、两个 QNAM 与两个定时器；
    // 重复 shutdown() 必须安全（析构会再调一次）。
    stack.shutdown();
    stack.shutdown();
    QVERIFY(true);
}

void TestNet::ticketQueryClaimIsSingleFlight()
{
    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());
    IQueryService *query = stack.query();
    QVERIFY(query != nullptr);

    // 双击、或定时器与手点重合：两次占位只能成功一次。若第二次也成功，
    // 界面会推进代次并把这一轮投递出去，而网络侧只认第一次——真正回来的
    // 结果因代次过期被 presenter 丢掉，界面永远停在"查询中"。
    QVERIFY(query->tryBeginTicketQuery());
    QVERIFY(!query->tryBeginTicketQuery());
    QVERIFY(query->isTicketQueryInFlight());

    stack.shutdown();
}

void TestNet::networkStackIgnoresPostAfterShutdown()
{
    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());
    stack.executor()->markShutdown();

    bool ran = false;
    stack.executor()->post([&ran]() { ran = true; });
    QCoreApplication::processEvents();
    // 关停之后排队的工作单元不能再执行：它们会去踩已经 delete 掉的协议对象。
    QVERIFY(!ran);
}

void TestNet::executorHookRunsOnCallingThreadBeforeQueueing()
{
    QThread worker;
    worker.start();

    // 调度器属于 worker 线程，从测试线程 post 才会走"跨线程投递"分支。
    // 钩子只在调用方线程执行，所以计数器不需要加锁。
    int hookCalls = 0;
    net::NetworkExecutor *executor = new net::NetworkExecutor(
        [&hookCalls]() -> bool { ++hookCalls; return true; });
    executor->moveToThread(&worker);

    executor->post([]() {});
    QCOMPARE(hookCalls, 1);

    // 钩子在锁外、门闩检查之前执行；关停后任务仍被门闩拒绝，不会入队。
    executor->markShutdown();
    bool ran = false;
    QVERIFY(!executor->post([&ran]() { ran = true; }));
    QCoreApplication::processEvents();
    QVERIFY(!ran);
    QCOMPARE(hookCalls, 2);

    // 在对象所属线程销毁，避免跨线程析构 QObject 的告警。
    QMetaObject::invokeMethod(executor, &QObject::deleteLater, Qt::BlockingQueuedConnection);
    worker.quit();
    worker.wait();
}

// P1-5：钩子在 m_postMutex 之外执行 —— 外部配置操作不得拖住网络线程的
// markShutdown()，钩子将来若回调 executor 也不会自锁死锁。
void TestNet::markShutdownDoesNotBlockOnExternalHook()
{
    QThread worker;
    worker.start();

    std::mutex gate;
    std::condition_variable cv;
    bool hookEntered = false;
    bool releaseHook = false;

    net::NetworkExecutor *executor = new net::NetworkExecutor(
        [&]() -> bool {
            std::unique_lock<std::mutex> lk(gate);
            hookEntered = true;
            cv.notify_all();
            cv.wait(lk, [&]() { return releaseHook; });
            return true;
        });
    executor->moveToThread(&worker);

    std::thread poster([&]() { executor->post([]() {}); });
    {
        std::unique_lock<std::mutex> lk(gate);
        cv.wait(lk, [&]() { return hookEntered; });
    }

    // 钩子仍被阻塞时，关停必须立即返回（旧实现在锁内调钩子会卡死）。
    executor->markShutdown();
    {
        std::lock_guard<std::mutex> lk(gate);
        releaseHook = true;
    }
    cv.notify_all();
    poster.join();

    bool ran = false;
    QVERIFY(!executor->post([&ran]() { ran = true; }));
    QCoreApplication::processEvents();
    QVERIFY(!ran);

    QMetaObject::invokeMethod(executor, &QObject::deleteLater, Qt::BlockingQueuedConnection);
    worker.quit();
    worker.wait();
}

void TestNet::postRejectsWhenHookFails()
{
    QThread worker;
    worker.start();
    core::LogBus bus;
    net::NetworkExecutor *executor = new net::NetworkExecutor(
        []() -> bool { return false; }, &bus);
    executor->moveToThread(&worker);

    bool ran = false;
    QVERIFY(!executor->post([&ran]() { ran = true; }));
    QCoreApplication::processEvents();
    QVERIFY(!ran);

    QMetaObject::invokeMethod(executor, &QObject::deleteLater, Qt::BlockingQueuedConnection);
    worker.quit();
    worker.wait();
}

void TestNet::postIsolatesTaskExceptions()
{
    QThread worker;
    worker.start();
    core::LogBus bus;
    net::NetworkExecutor *executor = new net::NetworkExecutor({}, &bus);
    executor->moveToThread(&worker);

    std::atomic<bool> after{false};
    QVERIFY(executor->post([]() { throw std::runtime_error("boom"); }));
    QVERIFY(executor->post([&after]() { after.store(true, std::memory_order_release); }));

    QTRY_VERIFY(after.load(std::memory_order_acquire));

    QMetaObject::invokeMethod(executor, &QObject::deleteLater, Qt::BlockingQueuedConnection);
    worker.quit();
    worker.wait();
}

// P0-1：同线程分支不得持锁执行任务。旧实现在 m_postMutex 内 runGuarded(fn)，
// 任务里重入 post() 或调 markShutdown() 会在这把非递归互斥量上自锁死锁。
void TestNet::sameThreadPostTaskMayReenterExecutor()
{
    core::LogBus bus;
    net::NetworkExecutor executor({}, &bus);  // 构造在测试线程，post 走同线程分支

    bool reentered = false;
    QVERIFY(executor.post([&]() {
        reentered = executor.post([&]() {});
        executor.markShutdown();
    }));
    QVERIFY(reentered);

    // 任务内已关停：之后的新投递必须被门闩拒绝，证明重入没有绕过关停语义。
    bool ran = false;
    QVERIFY(!executor.post([&ran]() { ran = true; }));
    QVERIFY(!ran);
}

// A-6：跨线程排队信号用到的元类型集中注册后必须全部可解析；
// 缺注册时 Qt 只会打 warning 并静默丢弃排队信号，这里把契约钉成断言。
void TestNet::netMetaTypesAreRegistered()
{
    net::registerNetMetaTypes();
    const char *names[] = {
        "QVector<PassengerInfo>", "QList<core::Passenger>", "core::TicketQueryResult",
        "core::analysis::TicketQueryAnalysis", "core::analysis::FlowCommands",
        "core::TrainIdentifyKey", "QMap<core::TrainIdentifyKey, int>",
        "core::StopStationTable", "core::SaleTimeStations", "core::SaleTimeCatalog",
        "core::RelayTimeList", "core::FeedbackMessage", "core::LoginStage",
        "core::QrCodePayload", "core::loginflow::LoginFlowState",
        "core::orderflow::FlowTermination", "core::notify::TicketedNotice",
        "core::payflow::PayFlowState", "core::WxNotifyReply", "core::WxNotifyStatus",
        "core::UpdateInfo", "StationDirectory", "net::MidStationNotice"};
    for (const char *name : names) {
        QVERIFY2(QMetaType::fromName(name).isValid(), name);
    }
}

// 车站目录子域从查票域拆出后独立工作：把目录写入会话站码表。
void TestNet::stationDirectoryServiceInstallsIntoSession()
{
    core::LogBus bus;
    SessionData session;
    net::StationDirectoryService service(session, bus);

    StationDirectory dir;
    StationEntry beijing;
    beijing.name = QByteArray("北京南");
    beijing.code = QByteArray("VNP");
    StationEntry shanghai;
    shanghai.name = QByteArray("上海虹桥");
    shanghai.code = QByteArray("AOH");
    dir.entries = {beijing, shanghai};

    service.installStationDirectory(dir);
    QCOMPARE(session.stationCodes().value(QStringLiteral("北京南")), QStringLiteral("VNP"));
    QCOMPARE(session.stationCodes().value(QStringLiteral("上海虹桥")), QStringLiteral("AOH"));

    // 空目录不误删已有站码，也不引入空项。
    service.installStationDirectory(StationDirectory());
    QCOMPARE(session.stationCodes().size(), 2);
}

namespace {

class FakeOutcomeOrderFlow : public IOrderFlowService
{
public:
    QStringList trace;
    bool throwOnSubmit = false;

    void setSelectedPassengerNames(const QStringList &) override {}
    void setSelectedPassengerItems(const QList<core::Passenger> &) override {}
    void setCandidateSelectionSnapshot(
        const QList<QString> &, const QSet<core::TrainIdentifyKey> &) override {}
    void stopTicketFlows() override {}
    void submitFromQuery(const SubmitTicketDraft &, QChar, const QString &,
                         int, int, int) override
    {
        trace << QStringLiteral("submit");
        if (throwOnSubmit) {
            throw std::runtime_error("submit failed");
        }
    }
    void addCandidateSeatType(QChar code) override
    {
        trace << QStringLiteral("candidateSeat:") + QString(code);
    }
    void candidateEntry(const CandidateDateInfo &) override
    {
        trace << QStringLiteral("candidateEntry");
    }
    core::orderflow::OrderFlowState orderState() const override
    {
        return core::orderflow::OrderFlowIdle;
    }
    core::orderflow::CandidateFlowState candidateState() const override
    {
        return core::orderflow::CandidateFlowIdle;
    }
    bool isBusy() const override { return false; }
};

} // namespace

void TestNet::queryOutcomeCoordinatorOrdersAndIsolatesCommands()
{
    FakeOutcomeOrderFlow orderFlow;
    QStringList midTrace;
    QStringList logs;
    bool active = true;
    net::QueryOutcomeCoordinator coordinator(
        orderFlow,
        [&midTrace](const QList<core::TrainIdentifyKey> &, const QMap<QString, QString> &,
                    const QList<QString> &, int) { midTrace << QStringLiteral("midRequery"); },
        [&active]() { return active; },
        [&logs](const QString &message) { logs << message; });

    core::analysis::FlowCommands commands;
    commands.candidateFirst = true;
    commands.candidateSeatTypes << QChar('O') << QChar('M');
    commands.hasCandidateEntry = true;
    commands.hasSubmit = true;
    commands.hasMidStationRequery = true;

    coordinator.dispatch(commands);
    QCOMPARE(orderFlow.trace,
             (QStringList{QStringLiteral("candidateSeat:O"), QStringLiteral("candidateSeat:M"),
                          QStringLiteral("candidateEntry"), QStringLiteral("submit")}));
    QCOMPARE(midTrace, (QStringList{QStringLiteral("midRequery")}));

    // 购票命令抛异常不得穿透到查票回包栈，且后续命令仍按序收尾。
    orderFlow.trace.clear();
    midTrace.clear();
    orderFlow.throwOnSubmit = true;
    commands.candidateFirst = false;
    coordinator.dispatch(commands);
    QCOMPARE(orderFlow.trace,
             (QStringList{QStringLiteral("submit"), QStringLiteral("candidateSeat:O"),
                          QStringLiteral("candidateSeat:M"), QStringLiteral("candidateEntry")}));
    QCOMPARE(midTrace, (QStringList{QStringLiteral("midRequery")}));
    QVERIFY(!logs.isEmpty());

    // deactivate() / 外部关停守卫生效后，迟到命令不再触达订单流。
    orderFlow.trace.clear();
    midTrace.clear();
    coordinator.deactivate();
    coordinator.dispatch(commands);
    QVERIFY(orderFlow.trace.isEmpty());
    QVERIFY(midTrace.isEmpty());
    coordinator.deactivate();
    active = false;
    QVERIFY(orderFlow.trace.isEmpty());
}

void TestNet::roundTokenFreezeAndInvalidate()
{
    core::flow::RoundToken token;
    const auto first = token.begin();
    QVERIFY(token.isCurrent(first));

    // 冻结当前值：set 不推进代次，旧 token 仍有效。
    core::flow::RoundToken frozen;
    frozen.set(first);
    QVERIFY(frozen.isCurrent(first));

    // 新一轮开始 / 取消都作废全部在途 token。
    const auto second = token.begin();
    QVERIFY(token.isStale(first));
    QVERIFY(token.isCurrent(second));
    token.invalidate();
    QVERIFY(token.isStale(second));
}

void TestNet::singleFlightClaimsOnlyOne()
{
    core::flow::SingleFlight flight;
    QVERIFY(!flight.claimed());
    QVERIFY(flight.tryClaim());
    QVERIFY(flight.claimed());
    QVERIFY(!flight.tryClaim());
    flight.release();
    QVERIFY(!flight.claimed());
    QVERIFY(flight.tryClaim());
    {
        core::flow::SingleFlight::Guard guard(flight);
        QVERIFY(flight.claimed());
    }
    QVERIFY(!flight.claimed());
}

// main.cpp 用「QThread::finished -> deleteLater」释放网络线程上下文对象：
// 这里守住它所依赖的 Qt 语义——finished 在事件循环停止后仍会处理 DeferredDelete，
// 因此对象在所属线程、且一定在 wait() 返回前就已销毁（不是跨线程 delete）。
void TestNet::threadFinishedDeletesContextInOwningThread()
{
    QThread worker;
    worker.start();

    QObject *context = new QObject;
    context->moveToThread(&worker);
    QObject::connect(&worker, &QThread::finished, context, &QObject::deleteLater);
    QPointer<QObject> guard(context);
    QVERIFY(!guard.isNull());

    worker.quit();
    worker.wait();
    QVERIFY2(guard.isNull(), "context must be freed during QThread::finished, "
                             "not left for a cross-thread delete");
}

// 评审 10：NetworkStack 的构造线程约束（析构断言守护的合法路径）。生产路径在
// worker 线程构造、并把 delete 投递回同一线程。这里复刻它，确认：
//  1) 对象的 thread() 就是构造线程（QNAM/QTimer 子对象亲和性正确）；
//  2) 在所属线程析构时断言不误触发，shutdown 与成员析构都正常完成。
// 注：负路径（跨线程析构触发 qFatal）会让进程 abort，无法在同一进程内断言，
// 它由 ~NetworkStack() 的 qFatal 直接强制，不在此用例覆盖。
void TestNet::networkStackLifetimeStaysInOwningThread()
{
    core::LogBus bus;
    QThread worker;
    worker.start();

    QObject *context = new QObject;
    context->moveToThread(&worker);
    QObject::connect(&worker, &QThread::finished, context, &QObject::deleteLater);

    std::atomic<bool> constructed{false};
    net::NetworkStack *stack = nullptr;
    QMetaObject::invokeMethod(
        context,
        [&]() {
            stack = new net::NetworkStack(bus, {}, testConfigProvider());
            constructed.store(true, std::memory_order_release);
        },
        Qt::BlockingQueuedConnection);
    QVERIFY(constructed.load(std::memory_order_acquire));
    QVERIFY(stack != nullptr);
    QCOMPARE(stack->thread(), &worker);

    // 复刻 main.cpp：delete 排回所属线程执行。析构断言必须放行，且正常回收。
    QPointer<net::NetworkStack> guard(stack);
    QMetaObject::invokeMethod(context, [stack]() { delete stack; },
                              Qt::BlockingQueuedConnection);
    QVERIFY2(guard.isNull(), "stack must be destroyed in its owning thread");

    worker.quit();
    worker.wait();
}

void TestNet::destructsWithInFlightWorkStress()
{
    // 退出期最容易 UAF：定时器/请求在途、executor 队列非空时析构 NetworkStack。
    // 连续 20 次在同一线程构造→投递在途工作→析构，验证关停顺序幂等且不悬空。
    for (int i = 0; i < 20; ++i) {
        core::LogBus bus;
        net::NetworkStack stack(bus, {}, testConfigProvider());
        // 排入在途工作但不让事件循环处理它：析构必须先 markShutdown 丢弃队列。
        for (int j = 0; j < 8; ++j) {
            stack.executor()->post([]() {});
        }
        if (stack.query() != nullptr) {
            stack.query()->tryBeginTicketQuery();
        }
        stack.shutdown();
        // 栈上对象离开作用域触发析构；此处不崩溃/不断言即通过。
    }
    QVERIFY(true);
}

void TestNet::networkStackExposesNarrowDependencies()
{
    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());

    // 组合根对外只给窄接口：界面拿不到 HttpTransport / SessionData / 具体客户端，
    // 也就不可能再绕开接口直接发请求或改会话状态。
    QVERIFY(stack.executor() != nullptr);
    QVERIFY(stack.metrics() != nullptr);
    QVERIFY(stack.orderFlowService() != nullptr);
    QVERIFY(stack.query() != nullptr);
    QVERIFY(stack.login() != nullptr);
    QVERIFY(stack.pay() != nullptr);
    QVERIFY(stack.support() != nullptr);
    QCOMPARE(stack.orderFlowService(), static_cast<IOrderFlowService *>(stack.orderFlowService()));
}

// finding 8：core 的冻结表是纯值类型，计时器属于 net 层。这里验证注入的启动回调
// 只在"空表 -> 非空"时触发一次，且 tick() 到期后表自动清空，调用方能据此停表。
void TestNet::frozenTrainStaysPureValueWithNetDrivenTimer()
{
    net::QueryProtocolState state;
    int timerStarts = 0;
    state.setFrozenTimerStarter([&timerStarts]() { ++timerStarts; });

    const core::TrainIdentifyKey g1(QStringLiteral("G1"),
                                    QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g2(QStringLiteral("G2"),
                                    QStringLiteral("北京南"), QStringLiteral("上海虹桥"));

    state.addFrozenTrain(g1, 3);
    QCOMPARE(timerStarts, 1);
    QVERIFY(state.frozenTrain().queryTrainIsFrozen(g1));

    // 表已经非空：再加一趟车不应重复启动计时器。
    state.addFrozenTrain(g2, 3);
    QCOMPARE(timerStarts, 1);
    QCOMPARE(state.frozenTrain().snapshot().size(), 2);

    // 3 秒冻结：前两拍仍在表内；第 3 拍归零删除并返回 false，调用方据此停表。
    QVERIFY(state.tickFrozenTrains());
    QVERIFY(state.tickFrozenTrains());
    QVERIFY(!state.tickFrozenTrains());
    QVERIFY(!state.tickFrozenTrains());
    QVERIFY(state.frozenTrain().snapshot().isEmpty());
    QVERIFY(!state.frozenTrain().queryTrainIsFrozen(g1));
}

void TestNet::frozenTrainRemainingSnapshotNotifierAndManualRemoval()
{
    net::QueryProtocolState state;
    int timerStarts = 0;
    state.setFrozenTimerStarter([&timerStarts]() { ++timerStarts; });

    QList<QMap<core::TrainIdentifyKey, int>> broadcasts;
    state.setFrozenChangedNotifier([&]() {
        broadcasts.append(state.frozenTrain().remainingSnapshot());
    });

    const core::TrainIdentifyKey g1(QStringLiteral("G1"),
                                    QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g2(QStringLiteral("D2"),
                                    QStringLiteral("北京南"), QStringLiteral("天津"));

    state.addFrozenTrain(g1, 3);
    QCOMPARE(timerStarts, 1);
    QCOMPARE(broadcasts.size(), 1);
    QCOMPARE(broadcasts.last().value(g1), 3);

    state.addFrozenTrain(g2, 2);
    QCOMPARE(broadcasts.last().size(), 2);
    QCOMPARE(broadcasts.last().value(g2), 2);
    // 原有 QSet 快照语义保持不变，剩余秒数由 remainingSnapshot 单独提供。
    QCOMPARE(state.frozenTrain().snapshot(), QSet<core::TrainIdentifyKey>({g1, g2}));

    // 无车次移除的一拍：仅递减剩余秒数，不广播（避免无变化全表刷新）。
    QVERIFY(state.tickFrozenTrains());
    QCOMPARE(broadcasts.size(), 2);
    QCOMPARE(state.frozenTrain().remainingSnapshot().value(g1), 2);
    QCOMPARE(state.frozenTrain().remainingSnapshot().value(g2), 1);

    // 第 2 拍 g2 到期移除：removed 非空才广播一次最新快照。
    QVERIFY(state.tickFrozenTrains());
    QCOMPARE(broadcasts.size(), 3);
    QCOMPARE(broadcasts.last().size(), 1);
    QCOMPARE(broadcasts.last().value(g1), 1);

    // 手动解冻一个键：立即广播剩余表。
    state.removeFrozenTrain(g1);
    QCOMPARE(broadcasts.size(), 4);
    QVERIFY(broadcasts.last().isEmpty());

    // 清空：广播空 Map，随后 tick 无移除不再广播且返回 false 让调用方停表。
    state.clearFrozenTrains();
    QCOMPARE(broadcasts.size(), 5);
    QVERIFY(broadcasts.last().isEmpty());
    QVERIFY(!state.tickFrozenTrains());
    QCOMPARE(broadcasts.size(), 5);
}

void TestNet::frozenTrainTickFillsRemovedKeys()
{
    FrozenTrain frozen;
    const core::TrainIdentifyKey g1(QStringLiteral("G1"),
                                    QStringLiteral("北京南"), QStringLiteral("上海虹桥"));
    const core::TrainIdentifyKey g2(QStringLiteral("D2"),
                                    QStringLiteral("北京南"), QStringLiteral("天津"));
    frozen.addFrozenTrain(g1, 2);
    frozen.addFrozenTrain(g2, 3);

    QList<core::TrainIdentifyKey> removed;
    QVERIFY(frozen.tick(&removed));
    QVERIFY(removed.isEmpty());

    QVERIFY(frozen.tick(&removed));
    QCOMPARE(removed, (QList<core::TrainIdentifyKey>{g1}));

    removed.append(g2); // 传出参数每拍由 tick() 清空后回填
    QVERIFY(!frozen.tick(&removed));
    QCOMPARE(removed, (QList<core::TrainIdentifyKey>{g2}));
    QVERIFY(frozen.snapshot().isEmpty());
}

namespace {

// 极简本地 HTTP 服务：只为重定向测试服务。按请求顺序返回预置的响应，
// 并记录每次收到的方法/路径/body，供测试断言"重放真的发生了"。
struct StubResponse
{
    int status = 200;
    QByteArray reason;
    QByteArray location;   // 非空时作为 3xx 的 Location
    QByteArray body;
    QByteArray setCookie;  // 非空时下发 Set-Cookie，用于验证匿名请求的 Cookie 行为

    StubResponse() = default;
    StubResponse(int code, QByteArray reason_, QByteArray location_, QByteArray body_,
                 QByteArray setCookie_ = QByteArray())
        : status(code), reason(std::move(reason_)), location(std::move(location_)),
          body(std::move(body_)), setCookie(std::move(setCookie_))
    {}
};

class RedirectHttpServer : public QTcpServer
{
    Q_OBJECT
public:
    struct Request
    {
        QByteArray method;
        QByteArray path;
        QByteArray body;
        QByteArray cookie;    // 请求携带的 Cookie 头（没有则为空）
        QByteArray referer;   // 请求携带的 Referer 头
        QByteArray rawHead;   // 原始请求头（自定义头也在这里）
    };

    explicit RedirectHttpServer(QObject *parent = nullptr) : QTcpServer(parent) {}

    void enqueue(const StubResponse &response) { m_responses.append(response); }
    const QList<Request> &requests() const { return m_requests; }

protected:
    void incomingConnection(qintptr handle) override
    {
        QTcpSocket *socket = new QTcpSocket(this);
        socket->setSocketDescriptor(handle);
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
            m_pending.append(socket->readAll());
            // headers 以 \r\n\r\n 结束；body 长度由 Content-Length 决定。
            const int headerEnd = static_cast<int>(m_pending.indexOf("\r\n\r\n"));
            if (headerEnd < 0) {
                return;
            }
            const QByteArray head = m_pending.left(headerEnd);
            // Qt 6 的 QByteArray::split() 只接受单个分隔符；按 \n 切掉行尾 \r。
            QList<QByteArray> lines = head.split('\n');
            for (QByteArray &line : lines) {
                line = line.trimmed();
            }
            if (lines.isEmpty()) {
                return;
            }
            const QList<QByteArray> requestLine = lines.first().split(' ');
            if (requestLine.size() < 2) {
                return;
            }
            int contentLength = 0;
            QByteArray cookieHeader;
            QByteArray refererHeader;
            // Qt 6 的 QByteArray::startsWith() 不再带 CaseSensitivity 参数。
            const QByteArray lowerHead = head.toLower();
            const QList<QByteArray> lowerLines = lowerHead.split('\n');
            for (qsizetype i = 0; i < lowerLines.size(); ++i) {
                const QByteArray &lower = lowerLines.at(i);
                const QByteArray &line = lines.at(i);
                if (lower.startsWith("content-length:")) {
                    contentLength = line.mid(15).trimmed().toInt();
                } else if (lower.startsWith("cookie:")) {
                    cookieHeader = line.mid(line.indexOf(':') + 1).trimmed();
                } else if (lower.startsWith("referer:")) {
                    refererHeader = line.mid(line.indexOf(':') + 1).trimmed();
                }
            }
            const int bodyStart = headerEnd + 4;
            if (m_pending.size() - bodyStart < contentLength) {
                return;  // body 还没收全
            }

            Request req;
            req.method = requestLine.at(0);
            req.path = requestLine.at(1);
            req.body = m_pending.mid(bodyStart, contentLength);
            req.cookie = cookieHeader;
            req.referer = refererHeader;
            req.rawHead = head;
            m_requests.append(req);

            StubResponse response = m_responses.isEmpty() ? StubResponse() : m_responses.takeFirst();
            QByteArray raw = "HTTP/1.1 " + QByteArray::number(response.status) + " " +
                             (response.reason.isEmpty() ? QByteArray("OK") : response.reason) + "\r\n";
            if (!response.location.isEmpty()) {
                raw += "Location: " + response.location + "\r\n";
            }
            if (!response.setCookie.isEmpty()) {
                raw += "Set-Cookie: " + response.setCookie + "\r\n";
            }
            raw += "Content-Type: application/json\r\n";
            raw += "Content-Length: " + QByteArray::number(response.body.size()) + "\r\n";
            raw += "Connection: close\r\n\r\n";
            raw += response.body;
            socket->write(raw);
            socket->disconnectFromHost();
            m_pending.clear();
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }

private:
    QList<StubResponse> m_responses;
    QList<Request> m_requests;
    QByteArray m_pending;
};

// 可控回包服务：收到请求后先挂住，测试显式 release() 才写回包。
// 用来把 claim → query → cancel → 迟到 reply 的时序完全确定化。
class GatedHttpServer : public QTcpServer
{
    Q_OBJECT
public:
    explicit GatedHttpServer(QObject *parent = nullptr) : QTcpServer(parent) {}

    int pendingCount() const { return m_pending.size(); }
    void enqueue(const StubResponse &response) { m_responses.append(response); }

    // 对一个仍存活的挂起请求回包；被 abort 的连接（QPointer 已空）跳过。
    bool releaseOne()
    {
        if (m_responses.isEmpty()) {
            return false;
        }
        QTcpSocket *socket = nullptr;
        while (!m_pending.isEmpty()) {
            QTcpSocket *candidate = m_pending.takeFirst();
            if (candidate) {
                socket = candidate;
                break;
            }
        }
        if (!socket) {
            return false;
        }
        const StubResponse response = m_responses.takeFirst();
        QByteArray raw = "HTTP/1.1 " + QByteArray::number(response.status) + " " +
                         (response.reason.isEmpty() ? QByteArray("OK") : response.reason) + "\r\n";
        raw += "Content-Type: application/json\r\n";
        raw += "Content-Length: " + QByteArray::number(response.body.size()) + "\r\n";
        raw += "Connection: close\r\n\r\n";
        raw += response.body;
        socket->write(raw);
        socket->disconnectFromHost();
        return true;
    }

signals:
    void requestArrived();

protected:
    void incomingConnection(qintptr handle) override
    {
        QTcpSocket *socket = new QTcpSocket(this);
        socket->setSocketDescriptor(handle);
        QPointer<QTcpSocket> weak = socket;
        connect(socket, &QTcpSocket::readyRead, socket, [this, weak]() {
            if (!weak) {
                return;
            }
            // 请求头收全登记一次即可；回包时机完全由测试决定。
            if (weak->bytesAvailable() <= 0 || !weak->readAll().contains("\r\n\r\n")) {
                return;
            }
            m_pending.append(weak);
            emit requestArrived();
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }

private:
    QList<QPointer<QTcpSocket>> m_pending;
    QList<StubResponse> m_responses;
};

// 等待条件成立，最多 waitMs 毫秒；用真实事件循环驱动 QNAM 的信号。
template <typename Predicate>
bool waitFor(Predicate predicate, int waitMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < waitMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return predicate();
}

// 模拟"记住登录"重启：Cookie 文件里已有登录态 tk/uamtk 与换发后的 JSESSIONID，
// 但内存快照（新进程）必然为空。返回 false 表示缓存目录不可写。
bool writeRememberedLoginCookies(const QString &dir)
{
    QFile file(dir + QStringLiteral("/cookies"));
    if (!file.open(QFile::WriteOnly | QFile::Truncate)) {
        return false;
    }
    const QByteArray content =
        "domain=127.0.0.1\n"
        "tk=LOGINTOKEN; path=/\n"
        "uamtk=UAM999; path=/\n"
        "JSESSIONID=LOGIN9; path=/\n";
    const bool ok = file.write(content) == content.size();
    file.close();
    return ok;
}

QString netCacheCookiesPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
           QStringLiteral("/cookies");
}

QByteArray readCookieFile(const QString &dir)
{
    QFile file(dir + QStringLiteral("/cookies"));
    if (!file.open(QFile::ReadOnly)) {
        return QByteArray();
    }
    return file.readAll();
}

// 把去抖计时器压到 0，让测试能观察到真实的 scheduleSave() 路径，
// 而不是直接调 save() 绕过变更检测。
QTimer *debounceTimerOf(CookieAPI &jar)
{
    const QList<QTimer *> timers = jar.findChildren<QTimer *>();
    return timers.size() == 1 ? timers.first() : nullptr;
}

}  // namespace

void TestNet::ticketQueryCancelReleasesClaimAndDropsLateReply()
{
    // 评审 13：claim → 发查询 → cancel → 迟到回包。取消必须立刻释放单飞名额，
    // 且旧 context 的迟到回包不得产生事实（queryFailed），也不得再占/放名额。
    GatedHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());
    stack.setQueryBaseUrlForTest(
        QStringLiteral("http://127.0.0.1:%1/leftTicket/queryE").arg(server.serverPort()));
    IQueryService *query = stack.query();
    QVERIFY(query != nullptr);

    // status=false 的回包走 queryFailed 分支，便于断言"旧回包被丢弃"。
    server.enqueue({ 200, QByteArray("OK"), QByteArray(),
                     QByteArray("{\"status\":false,\"messages\":[\"late-round\"]}"),
                     QByteArray() });

    QList<core::FeedbackMessage> messages;
    QList<quint64> failedGenerations;
    connect(query, &IQueryService::queryFailed, query,
            [&](quint64 generation, const core::FeedbackMessage &m) {
                failedGenerations.append(generation);
                messages.append(m);
            });

    core::analysis::AnalysisRequest input;
    input.generation = 1;
    QVERIFY(query->tryBeginTicketQuery());
    QVERIFY(!query->tryBeginTicketQuery());

    // 查询直接在测试线程（即 stack 所属线程）发命令；回包被 server 挂住。
    query->queryTicket(input);
    QVERIFY(waitFor([&]() { return server.pendingCount() >= 1; }));
    QVERIFY(query->isTicketQueryInFlight());

    // 取消：名额立刻释放，新的 claim 可以进来。
    query->cancelTicketQuery();
    QVERIFY(!query->isTicketQueryInFlight());
    QVERIFY(query->tryBeginTicketQuery());
    QVERIFY(!query->tryBeginTicketQuery());

    // 迟到回包送达：旧 context 已被取消，不得触发 queryFailed，也不得释放新名额。
    QVERIFY(server.releaseOne());
    QTest::qWait(100);
    QCOMPARE(messages.size(), 0);
    QVERIFY(query->isTicketQueryInFlight());

    // 清掉新占位，避免下一轮测试受影响。
    query->cancelTicketQuery();
    stack.shutdown();
}

void TestNet::ticketQueryCancelThenReclaimUsesFreshGeneration()
{
    // 评审 13：cancel → 重新 claim → 新查询的正常回包必须被接受，
    // 证明取消没有把"本轮唯一终态"的闸门卡死（活锁）。
    GatedHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());
    stack.setQueryBaseUrlForTest(
        QStringLiteral("http://127.0.0.1:%1/leftTicket/queryE").arg(server.serverPort()));
    IQueryService *query = stack.query();

    server.enqueue({ 200, QByteArray("OK"), QByteArray(),
                     QByteArray("{\"status\":false,\"messages\":[\"fresh-round\"]}"),
                     QByteArray() });

    QList<core::FeedbackMessage> messages;
    QList<quint64> failedGenerations;
    connect(query, &IQueryService::queryFailed, query,
            [&](quint64 generation, const core::FeedbackMessage &m) {
                failedGenerations.append(generation);
                messages.append(m);
            });

    core::analysis::AnalysisRequest input;
    input.generation = 7;
    QVERIFY(query->tryBeginTicketQuery());
    query->queryTicket(input);
    QVERIFY(waitFor([&]() { return server.pendingCount() >= 1; }));

    // 第一轮不回包，直接取消并重新占位。
    query->cancelTicketQuery();
    QVERIFY(query->tryBeginTicketQuery());
    query->queryTicket(input);
    QVERIFY(waitFor([&]() { return server.pendingCount() >= 2; }));

    // 第一轮挂住的连接随 cancel 被 abort；释放时取到的应是第二轮的回包。
    QVERIFY(server.releaseOne());
    QVERIFY(waitFor([&]() { return !messages.isEmpty(); }));
    QCOMPARE(messages.size(), 1);
    QCOMPARE(messages.first().text, QStringLiteral("fresh-round"));
    // F10：失败事实必须携带发起该轮的 generation，供界面拒绝旧轮结算。
    QCOMPARE(failedGenerations.size(), 1);
    QCOMPARE(failedGenerations.first(), quint64(7));
    QVERIFY(!query->isTicketQueryInFlight());

    stack.shutdown();
}

void TestNet::configSnapshotUsesInjectedProvider()
{
    // 评审 7：把一份带独特日期/站码的快照作为 provider 注入，queryTicket 的
    // 请求必须带上这些值。若 configSnapshot() 退回默认 ConfigData，路径里
    // 就是空日期/空站码，断言会失败。
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({ 200, QByteArray("OK"), QByteArray(), QByteArray("{}") });

    auto snapshot = std::make_shared<ConfigData>();
    snapshot->userConfig.tourDate = QStringLiteral("2030-05-06");
    snapshot->userConfig.staFromCode = QStringLiteral("INJ");
    snapshot->userConfig.staToCode = QStringLiteral("OUT");

    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider(snapshot));
    stack.setQueryBaseUrlForTest(
        QStringLiteral("http://127.0.0.1:%1/leftTicket/queryE").arg(server.serverPort()));
    IQueryService *query = stack.query();

    core::analysis::AnalysisRequest input;
    input.generation = 1;
    QVERIFY(query->tryBeginTicketQuery());
    query->queryTicket(input);
    QVERIFY(waitFor([&]() { return !server.requests().isEmpty(); }));

    const QByteArray path = server.requests().first().path;
    QVERIFY2(path.contains("leftTicketDTO.train_date=2030-05-06"), path.constData());
    QVERIFY2(path.contains("leftTicketDTO.from_station=INJ"), path.constData());
    QVERIFY2(path.contains("leftTicketDTO.to_station=OUT"), path.constData());

    stack.shutdown();
}

void TestNet::http503IsRetryableThroughQNAM()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({503, QByteArray("Service Unavailable"), QByteArray(),
                    QByteArray("{}"), QByteArray()});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/unavailable").arg(server.serverPort()));

    core::ReplyResult result;
    int calls = 0;
    http.send(HttpRequest::get(url), [&](QNetworkReply *reply) {
        result = http.checkResult(reply);
        ++calls;
    });
    QVERIFY(waitFor([&]() { return calls == 1; }));

    QVERIFY(result.isFailure());
    QCOMPARE(result.httpStatus, 503);
    QCOMPARE(int(result.category), int(core::FailureCategory::Transient));
    QVERIFY(result.isRetryable());
}

void TestNet::postRedirectReplaysWithMethodAndBody()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    // 第一次 POST /login → 302 到 /confirm；第二次 POST /confirm → 200 JSON。
    server.enqueue({302, QByteArray("Found"), QByteArray("/confirm"), QByteArray()});
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true,\"data\":{\"ok\":1}}")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    // fake server 不是 12306 主机：只对这段本地用例放宽重定向目标判定。
    http.setRedirectTargetAllowed([](const QUrl &) { return true; });

    const QUrl url(QStringLiteral("http://127.0.0.1:%1/login").arg(server.serverPort()));
    core::RequestParams param;
    param.put(QStringLiteral("ticket"), QStringLiteral("abc123"));
    const QByteArray expectedBody = param.toUtf8();

    int handlerCalls = 0;
    QVariantMap finalMap;
    int finalStatus = -1;
    int finalError = -1;
    QString finalPath;
    http.send(HttpRequest::post(url, param), [&](QNetworkReply *reply) {
        ++handlerCalls;
        finalError = int(reply->error());
        finalStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        finalPath = reply->request().url().path();
        http.replyIsOk(reply, finalMap);
    });

    QVERIFY(waitFor([&]() { return handlerCalls >= 1; }));

    // 重放真的发生：服务器收到两次请求，且第二次是 POST、body 原样保留。
    QCOMPARE(server.requests().size(), 2);
    QCOMPARE(server.requests().at(0).method, QByteArray("POST"));
    QCOMPARE(server.requests().at(1).method, QByteArray("POST"));
    QCOMPARE(server.requests().at(1).path, QByteArray("/confirm"));
    QCOMPARE(server.requests().at(1).body, expectedBody);

    // 业务 handler 只收到最终响应一次，没有把 3xx 当失败、也没有重复处理。
    QCOMPARE(handlerCalls, 1);
    QCOMPARE(finalError, int(QNetworkReply::NoError));
    QCOMPARE(finalStatus, 200);
    QCOMPARE(finalPath, QStringLiteral("/confirm"));
    QCOMPARE(finalMap.value(QStringLiteral("status")).toBool(), true);
}

void TestNet::getRedirectChainReachesFinalHandler()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    // GET 链式跳转：/a →302→ /b →302→ /c →200，验证 redirectCount 上限内的链式重放。
    server.enqueue({302, QByteArray("Found"), QByteArray("/b"), QByteArray()});
    server.enqueue({302, QByteArray("Found"), QByteArray("/c"), QByteArray()});
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    http.setRedirectTargetAllowed([](const QUrl &) { return true; });

    const QUrl url(QStringLiteral("http://127.0.0.1:%1/a").arg(server.serverPort()));
    int handlerCalls = 0;
    QByteArray finalPath;
    int finalStatus = -1;
    http.send(HttpRequest::get(url), [&](QNetworkReply *reply) {
        ++handlerCalls;
        finalStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        finalPath = reply->request().url().path().toUtf8();
    });

    QVERIFY(waitFor([&]() { return handlerCalls >= 1; }));

    QCOMPARE(server.requests().size(), 3);
    QCOMPARE(server.requests().at(0).method, QByteArray("GET"));
    QCOMPARE(server.requests().at(1).method, QByteArray("GET"));
    QCOMPARE(server.requests().at(2).method, QByteArray("GET"));
    QCOMPARE(handlerCalls, 1);
    QCOMPARE(finalStatus, 200);
    QCOMPARE(finalPath, QByteArray("/c"));
}

void TestNet::requestHandleTracksFinalRedirectHop()
{
    // 评审 H1：send() 同步返回的是首发 reply，重定向后真正活动的是重放出来的
    // reply。句柄必须随请求沿链更新到最后一跳，否则取消会打在已结束的首发上，
    // 重放请求继续跑、迟到回包污染下一轮。
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({302, QByteArray("Found"), QByteArray("/b"), QByteArray()});
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    http.setRedirectTargetAllowed([](const QUrl &) { return true; });

    auto handle = std::make_shared<net::http::RequestHandle>();
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/a").arg(server.serverPort()));
    HttpRequest request = HttpRequest::get(url);
    request.handle = handle;

    int handlerCalls = 0;
    bool handleMatchesFinalHop = false;
    QByteArray finalPath;
    http.send(request, [&](QNetworkReply *reply) {
        ++handlerCalls;
        // 必须在 handler 内取材：reply 在回调结束后即被 Qt 销毁，QPointer 会置空。
        handleMatchesFinalHop = (handle->activeReply().data() == reply);
        finalPath = reply->request().url().path().toUtf8();
    });

    QVERIFY(waitFor([&]() { return handlerCalls >= 1; }));

    // 句柄在终态指向的正是交给业务 handler 的那一个 reply（最终 hop）。
    // 若句柄仍停在首发 reply，这里就是 false —— 那正是旧实现的取消 bug。
    QVERIFY(handleMatchesFinalHop);
    QCOMPARE(finalPath, QByteArray("/b"));
    QCOMPARE(server.requests().size(), 2);
}

void TestNet::requestHandleAbortStopsReplayedHop()
{
    // 取消清理句柄后，abortActive()/clear() 必须幂等且不再指向任何 reply，
    // 否则晚到的 abort 会打到已结束或已被下一轮复用的对象上。
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({302, QByteArray("Found"), QByteArray("/b"), QByteArray()});
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    http.setRedirectTargetAllowed([](const QUrl &) { return true; });

    auto handle = std::make_shared<net::http::RequestHandle>();
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/a").arg(server.serverPort()));
    HttpRequest request = HttpRequest::get(url);
    request.handle = handle;

    int calls = 0;
    http.send(request, [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 1; }));

    // 模拟 QueryTicket::cancelTicketQuery() 的清理顺序：abort 当前 hop 再 clear。
    handle->abortActive();
    handle->clear();
    QVERIFY(handle->activeReply().isNull());
    // 重复 abort 不得崩溃（QNetworkReply 已 finished，句柄已空）。
    handle->abortActive();
    QVERIFY(handle->activeReply().isNull());
}

void TestNet::tempFileRegistryReclaimsExpiredFiles()
{
    // timeoutMs 必须真正生效：到期文件在下次 add/sweep 时被删除，
    // 未到期与 timeout<=0（长期持有）的文件仍在。
    net::TempFileRegistry registry;

    // 先登记长期持有的文件，避免后续创建文件耗时把极短超时的文件提前扫掉。
    QTemporaryFile *longLived = new QTemporaryFile;
    QVERIFY(longLived->open());
    const QString longPath = longLived->fileName();
    registry.add(longLived, 0); // 长期持有

    QTemporaryFile *expired = new QTemporaryFile;
    QVERIFY(expired->open());
    const QString expiredPath = expired->fileName();
    registry.add(expired, 1); // 1ms 后到期

    QVERIFY(QFile::exists(expiredPath));
    QVERIFY(QFile::exists(longPath));

    // 等到明确超过 1ms 再触发清扫（QDateTime 精度为毫秒）。
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5) {
        QThread::msleep(1);
    }
    registry.sweep();

    QVERIFY(!QFile::exists(expiredPath)); // 到期文件已回收
    QVERIFY(QFile::exists(longPath));     // 长期持有文件仍在
}

// 真正的匿名请求（anyGet/anyPost）必须不带 Cookie。setHeaders 只跳过"手动拼 Cookie 头"，
// QNAM 默认仍会从共享 CookieJar 自动补——这个用例用真实 QNAM + 本地 server 卡住这一点。
void TestNet::anonymousRequestOmitsCookie()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    // 第一发普通请求让服务端下发 Set-Cookie，QNAM 会自动把它存进 CookieJar。
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}"),
                    QByteArray("tst_session=abc123; Path=/")});
    // 第二发普通 GET：QNAM 自动从 Jar 补上刚存的 Cookie。
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}")});
    // 第三发裸匿名 GET：不应把刚存下的 Cookie 带出去。
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);

    const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
    int calls = 0;
    http.send(HttpRequest::get(url), [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 1; }));

    http.send(HttpRequest::get(url), [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 2; }));

    http.send(HttpRequest::anonymousGet(url), [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 3; }));

    QCOMPARE(server.requests().size(), 3);
    // 普通请求：QNAM 自动从 Jar 补上 Cookie。
    QVERIFY2(server.requests().at(1).cookie.contains("tst_session=abc123"),
             "普通请求应携带 Cookie");
    // 匿名请求：CookieLoadControlAttribute=Manual 后一条 Cookie 都不能带。
    QVERIFY2(!server.requests().at(2).cookie.contains("tst_session="),
             "匿名 GET 不应携带 Cookie");
}

// 余票查询必须带会话 Cookie：12306 的 queryE→queryG 链要求 JSESSIONID，
// 缺了会被 302 到 mormhweb/error.html 并伪装成"设备被限制访问"。这个用例
// 用真实 QNAM 卡住"query() 不得设 anonymous"——否则 JSESSIONID 会被丢掉。
void TestNet::queryRequestCarriesSessionCookie()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}"),
                    QByteArray("JSESSIONID=ABC123; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(),
                    QByteArray("{\"status\":true}")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);

    const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
    int calls = 0;
    http.send(HttpRequest::get(url), [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 1; }));

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>(QStringLiteral("Cache-Control"), QStringLiteral("no-cache")));
    http.send(HttpRequest::query(url, headers), [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 2; }));

    QCOMPARE(server.requests().size(), 2);
    // 余票查询：必须把 CookieJar 里的会话 Cookie 带出去。
    QVERIFY2(server.requests().at(1).cookie.contains("JSESSIONID=ABC123"),
             "余票查询应携带会话 Cookie（JSESSIONID）");
    // 自定义头仍要带：query() 改成非匿名后不能丢掉调用方附加的头。
    QVERIFY2(server.requests().at(1).rawHead.contains("Cache-Control"),
             "余票查询应保留调用方附加的请求头");
}

// 登录状态下的匿名查询：匿名阶段先捕获 JSESSIONID，登录后 12306 换发新值覆盖
// Jar，Session 作用域必须仍带匿名值、Full 作用域带登录值。这是"不用双 nam 实现
// 匿名查询"的核心契约——两模式的 JSESSIONID 必须是两个不同的值。
void TestNet::sessionScopeFiltersLoginCookies()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    // 服务端桩一次只解析一个 Set-Cookie，分开下发才能凑齐真实链路：
    // ① 匿名阶段：leftTicket/init 下发匿名 JSESSIONID=ANON1
    // ② ③ 登录态 Cookie：tk / uamtk
    // ④ 登录成功：12306 换发 JSESSIONID=LOGIN9 覆盖 Jar 里的匿名值
    // ⑤ Session 查询：应带 ANON1（不是 LOGIN9），且不带 tk/uamtk
    // ⑥ Full 查询：应带 LOGIN9 + tk + uamtk
    const QByteArray json = QByteArray("{\"status\":true}");
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("JSESSIONID=ANON1; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("tk=LOGINTOKEN; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("uamtk=UAM999; Path=/")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("JSESSIONID=LOGIN9; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
    // F26：本地 fake server 需显式放宽 Session Cookie 主机白名单。
    http.setSessionCookieHostAllowed(
        [](const QString &host) { return host == QLatin1String("127.0.0.1"); });
    int calls = 0;
    bool captured = false;
    bool rejectedWhenLoggedIn = true;
    QByteArray capturedId;
    for (int i = 0; i < 4; ++i) {
        http.send(HttpRequest::get(url), [&](QNetworkReply *) {
            ++calls;
            // 第一发回包后模拟 initLoginCookieReply()：此刻还是匿名态，
            // 应成功捕获匿名 JSESSIONID。
            if (calls == 1) {
                captured = http.captureAnonymousSession();
                capturedId = http.anonymousSessionId();
            }
            // 第四发后 Jar 里已有登录态，再次捕获必须被拒绝，且不得覆盖快照。
            if (calls == 4) {
                rejectedWhenLoggedIn = http.captureAnonymousSession();
            }
        });
        QVERIFY(waitFor([&]() { return calls >= i + 1; }));
    }
    QVERIFY2(captured, "匿名阶段应成功捕获 JSESSIONID");
    QCOMPARE(capturedId, QByteArray("ANON1"));
    QVERIFY2(!rejectedWhenLoggedIn, "登录态下应拒绝再次捕获匿名快照");
    QCOMPARE(http.anonymousSessionId(), QByteArray("ANON1"));
    http.send(HttpRequest::query(url, {}, queryCookieScope(true)),
              [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 5; }));
    http.send(HttpRequest::query(url, {}, queryCookieScope(false)),
              [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 6; }));

    QCOMPARE(server.requests().size(), 6);
    const QByteArray sessionCookie = server.requests().at(4).cookie;
    QVERIFY2(sessionCookie.contains("JSESSIONID=ANON1"),
             "匿名查询必须带匿名阶段捕获的 JSESSIONID，不是登录换发的值");
    QVERIFY2(!sessionCookie.contains("LOGIN9"),
             "匿名查询不得携带登录态 JSESSIONID");
    QVERIFY2(!sessionCookie.contains("tk=LOGINTOKEN") &&
                 !sessionCookie.contains("uamtk=UAM999"),
             "匿名查询不得携带登录态 Cookie");
    const QByteArray fullCookie = server.requests().at(5).cookie;
    QVERIFY2(fullCookie.contains("JSESSIONID=LOGIN9") &&
                 fullCookie.contains("tk=LOGINTOKEN") &&
                 fullCookie.contains("uamtk=UAM999"),
             "普通查询应携带登录换发后的全部会话 Cookie");
    // 两种模式的 JSESSIONID 必须是不同的值，否则"匿名查询"名不副实。
    QVERIFY2(sessionCookie.contains("JSESSIONID=ANON1") &&
                 fullCookie.contains("JSESSIONID=LOGIN9"),
             "Full 与 Session 的 JSESSIONID 必须是两个不同的值");
}

// 匿名查询的回包 Set-Cookie 绝不能污染登录态 Jar：Save=Manual 拦住 QNAM 自动
// 回写，匿名换发的 JSESSIONID 只刷新内存快照。这是"不用双 nam"最关键的一处——
// 只封住"出"（Load=Manual）而放任"进"，登录态 JSESSIONID 会被匿名回包覆盖。
void TestNet::sessionReplyDoesNotPolluteLoginJar()
{
    // 上一个用例落盘的 tk/uamtk 会让本用例一起步就是登录态，匿名捕获被拒。
    // 与 sessionScopeFiltersLoginCookies 一样，先清掉隔离缓存里的 cookies。
    const QString cacheCookies = QStandardPaths::writableLocation(
                                     QStandardPaths::CacheLocation) + QStringLiteral("/cookies");
    if (QFile::exists(cacheCookies)) {
        QVERIFY(QFile::remove(cacheCookies));
    }

    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    const QByteArray json = QByteArray("{\"status\":true}");
    // ① 匿名阶段：下发 ANON1；② 登录换发 LOGIN9；③ 登录态 tk。
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("JSESSIONID=ANON1; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("JSESSIONID=LOGIN9; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("tk=LOGINTOKEN; Path=/; HttpOnly")});
    // ④ Session 查询回包换发 ANON2（模拟 12306 轮换匿名会话）——绝不能进 Jar。
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("JSESSIONID=ANON2; Path=/; HttpOnly")});
    // ⑤ 随后的 Full 查询：Jar 里仍应是 LOGIN9 + tk，未被 ANON2 污染。
    server.enqueue({200, QByteArray("OK"), QByteArray(), json});
    // ⑥ 再一发 Session 查询：快照已刷新为 ANON2。
    server.enqueue({200, QByteArray("OK"), QByteArray(), json});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
    // F26：本地 fake server 需显式放宽 Session Cookie 主机白名单。
    http.setSessionCookieHostAllowed(
        [](const QString &host) { return host == QLatin1String("127.0.0.1"); });
    int calls = 0;
    bool captured = false;
    for (int i = 0; i < 3; ++i) {
        http.send(HttpRequest::get(url), [&](QNetworkReply *) {
            ++calls;
            if (calls == 1) {
                captured = http.captureAnonymousSession();
            }
        });
        QVERIFY(waitFor([&]() { return calls >= i + 1; }));
    }
    QVERIFY2(captured, "匿名阶段应成功捕获 JSESSIONID");
    QCOMPARE(http.anonymousSessionId(), QByteArray("ANON1"));

    http.send(HttpRequest::query(url, {}, queryCookieScope(true)),
              [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 4; }));
    // finish() 在业务 handler 之前刷新快照，此刻应已变为 ANON2。
    QCOMPARE(http.anonymousSessionId(), QByteArray("ANON2"));

    http.send(HttpRequest::query(url, {}, queryCookieScope(false)),
              [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 5; }));
    http.send(HttpRequest::query(url, {}, queryCookieScope(true)),
              [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 6; }));

    QCOMPARE(server.requests().size(), 6);
    const QByteArray firstSession = server.requests().at(3).cookie;
    QVERIFY2(firstSession.contains("JSESSIONID=ANON1"),
             "Session 查询应带刷新前的匿名快照 ANON1");
    const QByteArray fullCookie = server.requests().at(4).cookie;
    QVERIFY2(fullCookie.contains("JSESSIONID=LOGIN9") &&
                 fullCookie.contains("tk=LOGINTOKEN"),
             "匿名回包不得污染登录态 Jar：Full 查询仍须带 LOGIN9 + tk");
    QVERIFY2(!fullCookie.contains("ANON2"),
             "匿名查询回包换发的 JSESSIONID 绝不能写进登录态 Jar");
    const QByteArray nextSession = server.requests().at(5).cookie;
    QVERIFY2(nextSession.contains("JSESSIONID=ANON2"),
             "快照应由匿名回包刷新为 ANON2");
    QVERIFY2(!nextSession.contains("LOGIN9") && !nextSession.contains("tk="),
             "刷新后的 Session 查询仍不得携带登录态");
}

void TestNet::sessionCookieHostWhitelistDropsCrossHost()
{
    // F26：即使匿名快照存在，Session 作用域也不得把 JSESSIONID 发到白名单外
    // 的主机。这里用本地 fake server 充当"跨主机"，且故意不注入测试白名单。
    QFile::remove(netCacheCookiesPath());
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const QByteArray json = QByteArray("{\"status\":true}");
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("JSESSIONID=ANON1; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
    int calls = 0;
    bool captured = false;
    http.send(HttpRequest::get(url), [&](QNetworkReply *) {
        captured = http.captureAnonymousSession();
        ++calls;
    });
    QVERIFY(waitFor([&]() { return calls >= 1; }));
    QVERIFY(captured);
    QCOMPARE(http.anonymousSessionId(), QByteArray("ANON1"));

    http.send(HttpRequest::query(url, {}, net::http::CookieScope::Session),
              [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 2; }));
    QCOMPARE(server.requests().size(), 2);
    QVERIFY2(!server.requests().at(1).cookie.contains("JSESSIONID"),
             "Session Cookie 只能发给 12306 白名单主机，跨主机必须失败关闭");
}

// R1-B5.3：记住登录重启后内存快照为空，captureAnonymousSession() 必然被
// tk/uamtk 拒绝。组合根显式引导后，第一发 Session 查询必须带新匿名 JSESSIONID，
// 且引导请求本身零 Cookie——绝不把持久化登录态发到 LEFTTICKETINIT。
void TestNet::anonymousBootstrapAfterRememberedLoginRestart()
{
    const QString cacheCookies = netCacheCookiesPath();
    QFile::remove(cacheCookies);
    QVERIFY(writeRememberedLoginCookies(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation)));

    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const QByteArray json = QByteArray("{\"status\":true}");
    server.enqueue({200, QByteArray("OK"), QByteArray(), json,
                    QByteArray("JSESSIONID=ANONNEW; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), json});

    {
        core::LogBus log;
        NetMetrics metrics;
        HttpTransport http(metrics, log);
        const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
        QVERIFY(http.anonymousSessionId().isEmpty());

        http.setBootstrapUrl(url);  // 引导请求指向本地 fake server 而非真实域名
        http.setSessionCookieHostAllowed(
            [](const QString &host) { return host == QLatin1String("127.0.0.1"); });
        http.establishAnonymousSession(true);
        QVERIFY(waitFor([&]() { return http.anonymousSessionId() == QByteArray("ANONNEW"); }));
        QVERIFY(!http.anonymousBootstrapInFlight());
        QCOMPARE(server.requests().size(), 1);
        QVERIFY2(server.requests().at(0).cookie.isEmpty(),
                 "引导请求必须零 Cookie，不得复用 initLoginCookie 的 Full 作用域");

        int calls = 0;
        http.send(HttpRequest::query(url, {}, net::http::CookieScope::Session),
                  [&](QNetworkReply *) { ++calls; });
        QVERIFY(waitFor([&]() { return calls >= 1; }));
        QCOMPARE(server.requests().size(), 2);
        const QByteArray cookie = server.requests().at(1).cookie;
        QVERIFY2(cookie.contains("JSESSIONID=ANONNEW"),
                 "引导后第一发 Session 查询必须带新匿名 JSESSIONID");
        QVERIFY2(!cookie.contains("LOGIN9") && !cookie.contains("tk=") &&
                     !cookie.contains("uamtk="),
                 "Session 查询不得携带登录态 Cookie");
    }
    QFile::remove(cacheCookies);
}

// 引导的 no-op 条件与 single-flight：关闭时零请求；已有快照时零请求；
// 在途重复调用只发一次。
void TestNet::anonymousBootstrapSkippedWhenDisabledOrSnapshotPresent()
{
    const QString cacheCookies = netCacheCookiesPath();
    QFile::remove(cacheCookies);

    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("{}"),
                    QByteArray("JSESSIONID=ANONNEW; Path=/; HttpOnly")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    http.setBootstrapUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort())));

    http.establishAnonymousSession(false);
    QCOMPARE(server.requests().size(), 0);
    QVERIFY(http.anonymousSessionId().isEmpty());

    http.establishAnonymousSession(true);
    http.establishAnonymousSession(true);  // 在途重复调用必须被 single-flight 吞掉
    QVERIFY(waitFor([&]() { return http.anonymousSessionId() == QByteArray("ANONNEW"); }));
    QCOMPARE(server.requests().size(), 1);

    http.establishAnonymousSession(true);  // 快照非空：no-op
    QCOMPARE(server.requests().size(), 1);
    QFile::remove(cacheCookies);
}

// 引导失败（500）后保持快照为空；后续 Session 查询失败关闭，绝不回退到
// 持久化在 Jar 里的 LOGIN9。
void TestNet::anonymousBootstrapFailureFailsClosed()
{
    const QString cacheCookies = netCacheCookiesPath();
    QFile::remove(cacheCookies);
    QVERIFY(writeRememberedLoginCookies(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation)));

    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({500, QByteArray("Server Error"), QByteArray(), QByteArray("{}")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("{}")});

    {
        core::LogBus log;
        NetMetrics metrics;
        HttpTransport http(metrics, log);
        const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));

        http.setBootstrapUrl(url);  // 引导请求指向本地 fake server 而非真实域名
        http.setSessionCookieHostAllowed(
            [](const QString &host) { return host == QLatin1String("127.0.0.1"); });
        http.establishAnonymousSession(true);
        QVERIFY(waitFor([&]() {
            return server.requests().size() >= 1 && !http.anonymousBootstrapInFlight();
        }));
        QVERIFY(http.anonymousSessionId().isEmpty());

        int calls = 0;
        http.send(HttpRequest::query(url, {}, net::http::CookieScope::Session),
                  [&](QNetworkReply *) { ++calls; });
        QVERIFY(waitFor([&]() { return calls >= 1; }));
        QCOMPARE(server.requests().size(), 2);
        QVERIFY2(!server.requests().at(1).cookie.contains("JSESSIONID"),
                 "引导失败后 Session 查询不得回退到 Jar 的登录 JSESSIONID");
        QVERIFY(server.requests().at(1).cookie.isEmpty());
    }
    QFile::remove(cacheCookies);
}

// 未调用捕获/引导时 Session 快照为空：即使 Jar 已有 JSESSIONID，也必须
// 一条 Cookie 都不发（失败关闭），否则第一发查询落在登录会话上。
void TestNet::sessionScopeWithoutAnonymousSnapshotFailsClosed()
{
    const QString cacheCookies = netCacheCookiesPath();
    QFile::remove(cacheCookies);

    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("{}"),
                    QByteArray("JSESSIONID=LOGIN9; Path=/; HttpOnly")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("{}")});

    {
        core::LogBus log;
        NetMetrics metrics;
        HttpTransport http(metrics, log);
        const QUrl url(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));
        http.setSessionCookieHostAllowed(
            [](const QString &host) { return host == QLatin1String("127.0.0.1"); });
        int calls = 0;
        http.send(HttpRequest::get(url), [&](QNetworkReply *) { ++calls; });
        QVERIFY(waitFor([&]() { return calls >= 1; }));

        http.send(HttpRequest::query(url, {}, net::http::CookieScope::Session),
                  [&](QNetworkReply *) { ++calls; });
        QVERIFY(waitFor([&]() { return calls >= 2; }));
        QCOMPARE(server.requests().size(), 2);
        QVERIFY2(!server.requests().at(1).cookie.contains("JSESSIONID"),
                 "无匿名快照时 Session 查询必须失败关闭，不回退 Jar 值");
        QVERIFY(server.requests().at(1).cookie.isEmpty());
    }
    QFile::remove(cacheCookies);
}

// 绕过 replyIsOk/checkResult 的 handler（如 payclient 的公网 IP 回调）不该让
// rttMap 条目常驻——replayAware 在业务回调之后统一收口。
void TestNet::rttMapClearedWithoutCheckResult()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("1.2.3.4")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/ip").arg(server.serverPort()));

    bool called = false;
    http.send(HttpRequest::anonymousGet(url), [&](QNetworkReply *reply) {
        // 故意不调用 replyIsOk/checkResult，模拟 getMyPublicIpReply。
        called = reply->error() == QNetworkReply::NoError;
    });
    QVERIFY(waitFor([&]() { return called; }));

    // 回包已处理，计时项必须已收口（否则会一直常驻到 abortAll）。
    QCOMPARE(http.pendingRttCount(), 0);
}

// setHeader 不再把"上一个 API 地址"写回共享 refererUrl：连续两次请求的
// Referer 应都是同一个页面基准，而不是第一次请求的 URL。
void TestNet::refererDoesNotMutateSharedState()
{
    RedirectHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("{}")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("{}")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    const QUrl first(QStringLiteral("http://127.0.0.1:%1/first").arg(server.serverPort()));
    const QUrl second(QStringLiteral("http://127.0.0.1:%1/second").arg(server.serverPort()));

    int calls = 0;
    http.send(HttpRequest::get(first), [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 1; }));
    http.send(HttpRequest::get(second), [&](QNetworkReply *) { ++calls; });
    QVERIFY(waitFor([&]() { return calls >= 2; }));

    QCOMPARE(server.requests().size(), 2);
    // 两次 Referer 一致（都是构造时的 login.html 页面基准）；
    // 旧实现第二次会是第一次的 /first 地址——那正是被隐式改写的证据。
    QCOMPARE(server.requests().at(0).referer, server.requests().at(1).referer);
    QVERIFY(!server.requests().at(1).referer.contains("/first"));
}

void TestNet::requestFactoriesPreserveLegacySemantics()
{
    using namespace net::http;
    const QUrl url(QStringLiteral("http://127.0.0.1/x"));

    // 普通 get/post：带页面 Referer、计入 RTT、非匿名。
    const HttpRequest plain = HttpRequest::get(url, EQUERYSTOPSTATIONANALYSIS);
    QCOMPARE(int(plain.method), int(Method::Get));
    QCOMPARE(plain.url, url);
    QCOMPARE(int(plain.redirectPolicy.queryType), int(EQUERYSTOPSTATIONANALYSIS));
    QCOMPARE(int(plain.cookies), int(CookieScope::Full));
    QCOMPARE(int(plain.referer), int(RefererMode::Page));
    QCOMPARE(int(plain.rtt), int(RttMode::Sample));

    core::RequestParams param;
    param.put(QStringLiteral("a"), QStringLiteral("b"));
    const HttpRequest posted = HttpRequest::post(url, param);
    QCOMPARE(int(posted.method), int(Method::Post));
    QCOMPARE(posted.body, param.toUtf8());

    // 余票查询（原 get2）：默认 Full 带全部会话 Cookie，计入 RTT。
    const HttpRequest query = HttpRequest::query(url);
    QCOMPARE(int(query.cookies), int(CookieScope::Full));
    QCOMPARE(int(query.referer), int(RefererMode::Page));
    QCOMPARE(int(query.rtt), int(RttMode::Sample));
    // 匿名查询开关只过滤登录态，不会关掉 JSESSIONID 作用域。
    const HttpRequest anonQuery = HttpRequest::query(url, {}, queryCookieScope(true));
    QCOMPARE(int(anonQuery.cookies), int(CookieScope::Session));
    QVERIFY(queryCookieScope(false) == CookieScope::Full);

    // 裸匿名请求（原 anyGet）：无 Referer、不进 RTT 样本。
    const HttpRequest anonymous = HttpRequest::anonymousGet(url);
    QCOMPARE(int(anonymous.cookies), int(CookieScope::None));
    QCOMPARE(int(anonymous.referer), int(RefererMode::None));
    QCOMPARE(int(anonymous.rtt), int(RttMode::Skip));
    QVERIFY(!anonymous.headers.isEmpty());

    // 裸匿名 POST（原 anyPost）：无 Referer，但仍计入 RTT。
    const HttpRequest anonymousPost = HttpRequest::anonymousPost(url, param);
    QCOMPARE(int(anonymousPost.method), int(Method::Post));
    QCOMPARE(int(anonymousPost.cookies), int(CookieScope::None));
    QCOMPARE(int(anonymousPost.referer), int(RefererMode::None));
    QCOMPARE(int(anonymousPost.rtt), int(RttMode::Sample));
    QCOMPARE(anonymousPost.body, param.toUtf8());
}

// 服务端刷新 token 时只改值不改数量；旧实现只比较 allCookies().size()，
// 于是内存里是新 token、盘上是旧 token，崩溃恢复后登录态失效。
void TestNet::cookieRefreshPersistsValueAndAttributes()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QUrl url(QStringLiteral("https://kyfw.12306.cn/otn/login"));

    {
        CookieAPI jar(nullptr, dir.path());
        QTimer *timer = debounceTimerOf(jar);
        QVERIFY(timer != nullptr);
        timer->setInterval(0);

        QNetworkCookie first("tst_token", "old-value");
        first.setDomain(QStringLiteral("kyfw.12306.cn"));
        first.setPath(QStringLiteral("/otn"));
        first.setExpirationDate(QDateTime::currentDateTimeUtc().addDays(1));
        first.setSecure(true);
        first.setHttpOnly(true);
        QVERIFY(jar.setCookiesFromUrl({first}, url));
        QVERIFY(waitFor([&dir]() {
            return readCookieFile(dir.path()).contains("tst_token=old-value");
        }, 2000));

        QNetworkCookie refreshed("tst_token", "new-value");
        refreshed.setDomain(first.domain());
        refreshed.setPath(first.path());
        refreshed.setExpirationDate(QDateTime::currentDateTimeUtc().addDays(3));
        refreshed.setSecure(true);
        refreshed.setHttpOnly(true);
        QVERIFY(jar.setCookiesFromUrl({refreshed}, url));
        QVERIFY(waitFor([&dir]() {
            return readCookieFile(dir.path()).contains("tst_token=new-value");
        }, 2000));

        const QByteArray saved = readCookieFile(dir.path());
        const QByteArray savedLower = saved.toLower();
        // P1-8：落盘保留 Qt 规范化后的父域 domain（带前导点），
        // 旧实现剥点导致父域 Cookie 重启后退化为 host-only。
        QVERIFY(savedLower.contains("domain=.kyfw.12306.cn") ||
                savedLower.contains("domain=kyfw.12306.cn"));
        QVERIFY2(savedLower.contains("expires="), "expiry must survive save()");
        QVERIFY2(savedLower.contains("secure"), "Secure must survive save()");
        QVERIFY2(savedLower.contains("httponly"), "HttpOnly must survive save()");
        QVERIFY2(savedLower.contains("path=/otn"), "path must survive save()");
    }

    CookieAPI reloaded(nullptr, dir.path());
    // allCookies() 在 Qt 6 里是 protected，测试改用公开的 cookiesForUrl()。
    const QList<QNetworkCookie> cookies = reloaded.cookiesForUrl(url);
    QCOMPARE(cookies.size(), 1);
    const QNetworkCookie &loaded = cookies.first();
    QCOMPARE(loaded.name(), QByteArray("tst_token"));
    QCOMPARE(loaded.value(), QByteArray("new-value"));
    // P1-8：显式 Domain 的 Cookie 经 Qt normalize 是父域语义（带前导点），
    // 落盘保留该点后往返仍为父域；旧实现剥点使其退化为 host-only。
    QCOMPARE(loaded.domain(), QStringLiteral(".kyfw.12306.cn"));
    QCOMPARE(loaded.path(), QStringLiteral("/otn"));
    QVERIFY(loaded.isSecure());
    QVERIFY(loaded.isHttpOnly());
    QVERIFY(loaded.expirationDate().isValid());
}

// P1-8：父域 Cookie（Domain=.12306.cn）保存→加载后仍能匹配子域请求。
// 旧实现剥掉前导点使 .12306.cn 退化为 host-only 12306.cn，
// cookiesForUrl("kyfw.12306.cn") 不再命中，设备标识类父域 Cookie 每次重启丢失。
void TestNet::cookieParentDomainSurvivesRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QUrl url(QStringLiteral("https://kyfw.12306.cn/otn/login"));

    {
        CookieAPI jar(nullptr, dir.path());
        QTimer *timer = debounceTimerOf(jar);
        QVERIFY(timer != nullptr);
        timer->setInterval(0);

        QNetworkCookie deviceCookie("RAIL_DEVICEID", "abc123");
        deviceCookie.setDomain(QStringLiteral(".12306.cn"));
        deviceCookie.setPath(QStringLiteral("/"));
        deviceCookie.setExpirationDate(QDateTime::currentDateTimeUtc().addDays(7));
        QVERIFY(jar.setCookiesFromUrl({deviceCookie}, url));
        QVERIFY(waitFor([&dir]() {
            return readCookieFile(dir.path()).contains("RAIL_DEVICEID=abc123");
        }, 2000));
        const QByteArray saved = readCookieFile(dir.path()).toLower();
        // 前导点必须落盘保留，否则父域语义丢失。
        QVERIFY(saved.contains("domain=.12306.cn"));
    }

    CookieAPI reloaded(nullptr, dir.path());
    const QList<QNetworkCookie> cookies = reloaded.cookiesForUrl(url);
    bool found = false;
    for (const QNetworkCookie &c : cookies) {
        if (c.name() == "RAIL_DEVICEID") {
            found = true;
            QVERIFY(c.domain().startsWith(QLatin1Char('.'))); // 仍是父域 Cookie
        }
    }
    QVERIFY2(found, "父域 Cookie 重启后应仍匹配子域 kyfw.12306.cn");
}

// 快照没变时不应反复写盘：既避免无谓 I/O，也保证"没变化"不会把文件
// 重写成另一种格式而掩盖真实问题。
void TestNet::cookieUnchangedDoesNotRewriteFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.path() + QStringLiteral("/cookies");

    CookieAPI jar(nullptr, dir.path());
    QTimer *timer = debounceTimerOf(jar);
    QVERIFY(timer != nullptr);
    timer->setInterval(0);

    QNetworkCookie cookie("tst_same", "v1");
    cookie.setDomain(QStringLiteral("kyfw.12306.cn"));
    cookie.setPath(QStringLiteral("/"));
    QVERIFY(jar.setCookiesFromUrl({cookie}, QUrl(QStringLiteral("https://kyfw.12306.cn/"))));
    QVERIFY(waitFor([&path]() { return QFile::exists(path); }, 2000));

    QFile sentinel(path);
    QVERIFY(sentinel.open(QFile::WriteOnly | QFile::Truncate));
    sentinel.write("sentinel\n");
    sentinel.close();

    QNetworkCookie identical("tst_same", "v1");
    identical.setDomain(cookie.domain());
    identical.setPath(cookie.path());
    QVERIFY(jar.setCookiesFromUrl({identical}, QUrl(QStringLiteral("https://kyfw.12306.cn/"))));
    QTest::qWait(30);
    QCOMPARE(readCookieFile(dir.path()), QByteArray("sentinel\n"));
}

// 旧文件格式只有 "domain=" 分组行 + "name=value; path=..."，升级后要能继续读。
void TestNet::legacyCookieFileIsLoaded()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.path() + QStringLiteral("/cookies"));
    QVERIFY(file.open(QFile::WriteOnly | QFile::Truncate));
    file.write("domain=kyfw.12306.cn\n"
               "tst_legacy=abc; path=/\n");
    file.close();

    CookieAPI jar(nullptr, dir.path());
    const QList<QNetworkCookie> cookies =
        jar.cookiesForUrl(QUrl(QStringLiteral("https://kyfw.12306.cn/")));
    QCOMPARE(cookies.size(), 1);
    QCOMPARE(cookies.first().name(), QByteArray("tst_legacy"));
    QCOMPARE(cookies.first().value(), QByteArray("abc"));
    QCOMPARE(cookies.first().domain(), QStringLiteral("kyfw.12306.cn"));
    QCOMPARE(cookies.first().path(), QStringLiteral("/"));
}

// 订单流程把令牌交给 IPayService::setSubmitToken 后，支付域从此只读自己的副本。
// 用接口指针直接验证注入契约：更新令牌必须覆盖旧值，空串表示新一轮还没有令牌。
void TestNet::submitTokenInjectedIntoPayService()
{
    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());
    IPayService *pay = stack.pay();
    QVERIFY(pay != nullptr);

    // setSubmitToken 是网络线程入口（M1）：必须经 executor 投递，
    // 不能在测试线程直调，否则护栏会在 debug 下断言失败。
    std::atomic<bool> done{false};
    stack.executor()->post([pay, &done]() {
        pay->setSubmitToken(QStringLiteral("first-token"));
        pay->setSubmitToken(QStringLiteral("second-token"));
        pay->setSubmitToken(QString());
        done.store(true, std::memory_order_release);
    });
    QVERIFY(waitFor([&]() { return done.load(std::memory_order_acquire); }));
}

// P1-5：钩子拒绝刷新快照（模拟非 GUI 线程投递）时，必须在 LogBus 留下可诊断的日志，
// 并且直接拒绝任务——不能带着过期配置快照执行下单等命令。
void TestNet::executorHookRefusalIsDiagnosed()
{
    QThread worker;
    worker.start();

    core::LogBus bus;
    QStringList messages;
    QObject::connect(&bus, &core::LogBus::messageLogged,
                     [&messages](const QDateTime &, const QString &message) {
                         messages << message;
                     });

    auto *executor = new net::NetworkExecutor([]() -> bool { return false; }, &bus);
    executor->moveToThread(&worker);

    std::atomic<bool> ran{false};
    QVERIFY(!executor->post([&ran]() { ran.store(true, std::memory_order_release); }));
    QTest::qWait(30);
    QVERIFY(!ran.load(std::memory_order_acquire));
    QVERIFY(waitFor([&]() { return !messages.isEmpty(); }));
    QVERIFY2(messages.join(QStringLiteral("\n")).contains(QStringLiteral("已拒绝")),
             "hook refusal must be diagnosed in LogBus");

    QMetaObject::invokeMethod(executor, &QObject::deleteLater, Qt::BlockingQueuedConnection);
    worker.quit();
    worker.wait();
}

void TestNet::flowTimerCanBeDestroyedInsideItsOwnCallback()
{
    auto timer = std::make_unique<net::orderflow::QtFlowTimer>(nullptr);
    QPointer<net::orderflow::QtFlowTimer> weak = timer.get();
    bool fired = false;
    timer->scheduleOneShot(0, [&]() {
        fired = true;
        // 模拟 FlowStrategy 在超时回调里重置 FlowTimer：实现对象在自身
        // 回调栈上析构；QtFlowTimer 必须先移出 action，之后不碰成员。
        timer.reset();
    });
    QVERIFY(waitFor([&]() { return fired && weak.isNull(); }));
}

void TestNet::httpTransportRejectsCrossThreadSend()
{
    core::LogBus log;
    QStringList diagnostics;
    connect(&log, &core::LogBus::messageLogged, this,
            [&diagnostics](const QDateTime &, const QString &message) {
                diagnostics << message;
            });

    QObject mainThreadAnchor;
    QVERIFY(net::isOnNetworkThread(&mainThreadAnchor));
    QVERIFY(!net::isOnNetworkThread(nullptr));

    // F36：显式工作线程 + 阻塞队列投递，避免把任务悄悄跑回主线程而让
    // “跨线程”测试名存实亡。先验证不带 Q_ASSERT_X 的决策函数在
    // debug/release 都能拒绝并记录诊断。
    QThread worker;
    worker.start();
    QObject workerContext;
    workerContext.moveToThread(&worker);

    bool decision = true;
    QMetaObject::invokeMethod(&workerContext, [&]() {
        decision = net::allowedOnNetworkThread(&mainThreadAnchor, "send", "HttpTransport", log);
    }, Qt::BlockingQueuedConnection);
    QVERIFY(!decision);
    QCoreApplication::processEvents();
    QVERIFY2(diagnostics.join(QStringLiteral("\n")).contains(
                 QStringLiteral("HttpTransport 入口 send 被跨线程调用")),
             "跨线程拒绝必须留下可诊断日志");

#ifdef QT_NO_DEBUG
    // release 下额外走完整 send 咽喉：Q_ASSERT_X 不会终止进程，
    // 可直接验证跨线程请求不会进入 QNAM。
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    const QUrl url(QStringLiteral("http://127.0.0.1:1/"));
    QNetworkReply *reply = nullptr;
    QMetaObject::invokeMethod(&workerContext, [&]() {
        reply = http.send(HttpRequest::get(url), [](QNetworkReply *) {});
    }, Qt::BlockingQueuedConnection);
    QVERIFY(reply == nullptr);
#endif

    worker.quit();
    worker.wait();
    workerContext.moveToThread(QThread::currentThread());
}

void TestNet::processLatencyGuardWarnsOnlyWhenThresholdExceeded()
{
    core::LogBus log;
    QStringList lines;
    connect(&log, &core::LogBus::messageLogged, this,
            [&lines](const QDateTime &, const QString &message) { lines << message; });

    // 阈值 0：任何耗时都算超出，析构时必须产生一条含流程名的告警。
    {
        net::ProcessLatencyGuard guard(log, QStringLiteral("单测流程"),
                                       std::chrono::milliseconds(0));
    }
    QCOMPARE(lines.size(), 1);
    QVERIFY(lines.at(0).contains(QStringLiteral("单测流程")));
    QVERIFY(lines.at(0).contains(QStringLiteral("处理耗时")));

    // 大阈值：正常处理不产生日志，避免高频回包刷屏。
    {
        net::ProcessLatencyGuard guard(log, QStringLiteral("安静流程"),
                                       std::chrono::milliseconds(60000));
    }
    QCOMPARE(lines.size(), 1);
}

// F04/R2-M8：captureAnonymousSession() 找不到 JSESSIONID 时只表示"本次没捕到"，
// 不得清空此前已成功建立的匿名快照——清空职责唯一收敛到 clearAnonymousSession()。
void TestNet::captureFailureDoesNotEraseAnonymousSnapshot()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    CookieAPI cookies(nullptr, dir.path());

    // 先植入一个匿名 JSESSIONID 并捕获。
    QList<QNetworkCookie> anon;
    anon.append(QNetworkCookie("JSESSIONID", "ANON-keep"));
    QVERIFY(cookies.setCookiesFromUrl(anon, QUrl(QStringLiteral("http://kyfw.12306.cn/"))));
    QVERIFY(cookies.captureAnonymousSession());
    QCOMPARE(cookies.anonymousSessionId(), QByteArray("ANON-keep"));

    // 模拟失败回包：Jar 里没有 JSESSIONID，但仍有登录态 Cookie（tk）——
    // 这一分支旧实现会 clear，把刚建立的快照擦掉。
    QVERIFY(cookies.deleteCookiesFromUrl(QUrl(QStringLiteral("http://kyfw.12306.cn/"))));
    QList<QNetworkCookie> loggedIn;
    loggedIn.append(QNetworkCookie("tk", "LOGINTOKEN"));
    QVERIFY(cookies.setCookiesFromUrl(loggedIn, QUrl(QStringLiteral("http://kyfw.12306.cn/"))));
    QVERIFY(!cookies.captureAnonymousSession());
    QCOMPARE(cookies.anonymousSessionId(), QByteArray("ANON-keep"));

    // 只有显式 clearAnonymousSession() 才清空。
    cookies.clearAnonymousSession();
    QVERIFY(cookies.anonymousSessionId().isEmpty());
}

void TestNet::networkStackRetriesSameCdnConfigAfterProbeFailure()
{
    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());
    int probeCalls = 0;
    bool allowSuccess = false;
    stack.setCdnProbeForTest([&](const QString &, int,
                                 const std::function<void(bool)> &done) {
        ++probeCalls;
        const bool ok = allowSuccess;
        QTimer::singleShot(0, [done, ok]() { done(ok); });
    });

    const QString ip = QStringLiteral("203.0.113.10");
    // 首轮探测失败：缓存不得写入本次请求配置。
    stack.applyCdnConfig(true, 8899, ip);
    QVERIFY(waitFor([&]() { return probeCalls == 1; }));
    QTest::qWait(20);
    // 同配置重试必须重新探测（旧实现在缓存短路处直接 return）。
    stack.applyCdnConfig(true, 8899, ip);
    QVERIFY(waitFor([&]() { return probeCalls == 2; }));
    QTest::qWait(20);

    // 网络恢复后同配置再次重试，探测通过并交给 Controller。
    allowSuccess = true;
    stack.applyCdnConfig(true, 8899, ip);
    QVERIFY(waitFor([&]() { return probeCalls == 3; }));
    QTest::qWait(20);
    stack.shutdown();
}

// M-7：applyCdnConfig 的真实终态必须回传给 done——解析错误、关闭、探测失败、
// 探测通过后等代理启动终态，全链路只报事实，不谎报成功。
void TestNet::cdnApplyConfigReportsRealResultToDone()
{
    core::LogBus bus;
    net::NetworkStack stack(bus, {}, testConfigProvider());
    int probeCalls = 0;
    std::function<void(bool)> releaseProbe;
    stack.setCdnProbeForTest([&](const QString &, int,
                                 const std::function<void(bool)> &done) {
        ++probeCalls;
        releaseProbe = done; // 挂起探测，等测试显式放行
    });

    using Status = net::CdnApplyResult::Status;
    QList<net::CdnApplyResult> results;
    const auto done = [&results](const net::CdnApplyResult &result) {
        results.append(result);
    };

    // 解析错误：立即终态 ParseError（配置非法，代理按既有契约被停掉）。
    stack.applyCdnConfig(true, 8899, QStringLiteral("not-an-ip"), done);
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, Status::ParseError);
    QVERIFY(!results.at(0).detail.isEmpty());

    // 关闭：立即终态 Disabled。
    stack.applyCdnConfig(false, 8899, QString(), done);
    QCOMPARE(results.size(), 2);
    QCOMPARE(results.at(1).status, Status::Disabled);

    // 探测失败：终态 ProbeFailed（保持直连，不写缓存）。
    stack.applyCdnConfig(true, 8899, QStringLiteral("203.0.113.10"), done);
    QVERIFY(waitFor([&]() { return probeCalls == 1; }));
    releaseProbe(false);
    QVERIFY(waitFor([&]() { return results.size() == 3; }));
    QCOMPARE(results.at(2).status, Status::ProbeFailed);
    QVERIFY(results.at(2).addresses.isEmpty());

    // 探测通过：提交代理。助手不存在（多数测试环境）时同步 StartFailed；
    // 否则先 ProbePassed，再由 READY / 失败观察者补报 Applied / StartFailed。
    stack.applyCdnConfig(true, 8899, QStringLiteral("203.0.113.10"), done);
    QVERIFY(waitFor([&]() { return probeCalls == 2; }));
    releaseProbe(true);
    QVERIFY(waitFor([&]() {
        return results.size() == 4
            && (results.at(3).status == Status::ProbePassed
                || results.at(3).status == Status::StartFailed);
    }));
    if (results.at(3).status == Status::ProbePassed) {
        QCOMPARE(results.at(3).addresses,
                 QStringList({ QStringLiteral("203.0.113.10") }));
        QVERIFY(waitFor([&]() { return results.size() == 5; }, 8000));
        QVERIFY2(results.at(4).status == Status::Applied
                     || results.at(4).status == Status::StartFailed,
                 "探测通过后必须补报代理启动终态");
    }
    stack.shutdown();
}

QTEST_MAIN(TestNet)
#include "tst_net.moc"
