#include <QtTest/QtTest>

#include <QFile>

// 端点常量选错（confirmSingle 用了排队接口）这类错误类型系统拦不住，
// 只会在真实下单时才暴露。这组用例直接读源码，断言请求函数里发的是哪个端点。
class EndpointTest : public QObject
{
    Q_OBJECT

private slots:
    void confirmSingleUsesNonQueueEndpoint();
    void confirmSingleForQueueUsesQueueEndpoint();
    void candidateConfirmUsesCandidateEndpoint();
    void redirectsAreCapped();
    void midStationHasNoOwnerBackPointer();
    void httpTransportHasSingleSendEntry();

private:
    static QString readSource(const QString &relativePath);
    static QString functionBody(const QString &source, const QString &signature);
};

QString EndpointTest::readSource(const QString &relativePath)
{
    const QString path = QFINDTESTDATA(relativePath);
    if (path.isEmpty()) {
        return QString();
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString();
    }
    return QString::fromUtf8(file.readAll());
}

QString EndpointTest::functionBody(const QString &source, const QString &signature)
{
    const int start = source.indexOf(signature);
    if (start < 0) {
        return QString();
    }
    const int end = source.indexOf(QStringLiteral("\n}\n"), start);
    if (end < 0) {
        return QString();
    }
    return source.mid(start, end - start);
}

void EndpointTest::confirmSingleUsesNonQueueEndpoint()
{
    const QString body = functionBody(readSource(QStringLiteral("../../../src/net/orderflow/orderflowcontroller_requests.cpp")),
                                      QStringLiteral("bool OrderFlowController::confirmSingle()"));
    QVERIFY(!body.isEmpty());
    QVERIFY(body.contains(QStringLiteral("QStringLiteral(CONFIRMSINGLE)")));
    QVERIFY(!body.contains(QStringLiteral("CONFIRMSINGLEFORQUEUE")));
}

void EndpointTest::confirmSingleForQueueUsesQueueEndpoint()
{
    const QString body = functionBody(readSource(QStringLiteral("../../../src/net/orderflow/orderflowcontroller_requests.cpp")),
                                      QStringLiteral("bool OrderFlowController::confirmSingleForQueue()"));
    QVERIFY(!body.isEmpty());
    QVERIFY(body.contains(QStringLiteral("QStringLiteral(CONFIRMSINGLEFORQUEUE)")));
}

// 候补确认走的是另一个端点；订单与候补拆成两个控制器后，这个断言也拆成两条。
void EndpointTest::candidateConfirmUsesCandidateEndpoint()
{
    const QString body = functionBody(readSource(QStringLiteral("../../../src/net/orderflow/candidateflowcontroller_requests.cpp")),
                                      QStringLiteral("bool CandidateFlowController::confirmHB()"));
    QVERIFY(!body.isEmpty());
    QVERIFY(body.contains(QStringLiteral("CONFIRMHB")));
}

void EndpointTest::redirectsAreCapped()
{
    // 重定向必须封顶，否则被 302 循环拖死（也曾经把 302 的 body 当业务 JSON 解析）。
    // 上限与判定从 HttpTransport 拆到了请求值类型 / 重放策略 / 响应分类里，
    // 三个文件各自守住一段，缺一不可。
    const QString policy = readSource(QStringLiteral("../../../include/net/transport/http_request.h"));
    QVERIFY(policy.contains(QStringLiteral("kMaxRedirects = 5")));

    const QString replayer = readSource(QStringLiteral("../../../src/net/transport/redirect_replayer.cpp"));
    QVERIFY(replayer.contains(QStringLiteral("count < kMaxRedirects")));

    const QString classifier = readSource(QStringLiteral("../../../src/net/transport/reply_classifier.cpp"));
    QVERIFY(classifier.contains(QStringLiteral("redirectCount >= kMaxRedirects")));
}

// 中间站查询从三层包装合成一个类：没有 owner 反向指针，也不把共享状态的
// 所有权通过 session()/protocolState() 暴露出去；对外只有三个方法。
void EndpointTest::midStationHasNoOwnerBackPointer()
{
    const QString header = readSource(QStringLiteral("../../../include/net/query/midstation.h"));
    QVERIFY(!header.isEmpty());
    QVERIFY(!header.contains(QStringLiteral("class MidStationQuery")));
    QVERIFY(!header.contains(QStringLiteral("MidTrainQuery *owner = nullptr")));
    QVERIFY(!header.contains(QStringLiteral("net::QueryProtocolState &protocolState() const")));
    QVERIFY(!header.contains(QStringLiteral("SessionData &session() const")));
    QVERIFY(header.contains(QStringLiteral("void start(const MidStationSelection &selection)")));
    QVERIFY(header.contains(QStringLiteral("void stop()")));
    QVERIFY(header.contains(QStringLiteral("bool isComplete() const")));

    const QString impl = readSource(QStringLiteral("../../../src/net/query/midstation.cpp"));
    QVERIFY(!impl.contains(QStringLiteral("owner->")));
    QVERIFY(impl.contains(QStringLiteral("m_state.leftTicketUrl")));
    QVERIFY(impl.contains(QStringLiteral("m_state.frozenTrain")));
}

// 传输层只剩一个请求入口；请求形态由 HttpRequest 值描述，四项横切关注点
// 各有自己的策略对象，不再混在 HttpTransport 里。
void EndpointTest::httpTransportHasSingleSendEntry()
{
    const QString header = readSource(QStringLiteral("../../../include/net/transport/httptransport.h"));
    QVERIFY(!header.isEmpty());
    QVERIFY(header.contains(QStringLiteral("QNetworkReply *send(const net::http::HttpRequest &request, const ReplyHandler &handler)")));
    for (const QString &legacy : {
             QStringLiteral("void post("), QStringLiteral("void anyPost("),
             QStringLiteral("void get("), QStringLiteral("void get2("),
             QStringLiteral("QNetworkReply *anyGet("), QStringLiteral("void getWithHandler(")}) {
        QVERIFY2(!header.contains(legacy), qPrintable(QStringLiteral("旧重载回流: %1").arg(legacy)));
    }
    for (const QString &part : {
             QStringLiteral("RefererPolicy m_referer"), QStringLiteral("RttTracker m_rtt"),
             QStringLiteral("RedirectReplayer m_redirect"), QStringLiteral("ReplyClassifier m_classifier")}) {
        QVERIFY2(header.contains(part), qPrintable(QStringLiteral("缺少策略对象: %1").arg(part)));
    }

    const QString request = readSource(QStringLiteral("../../../include/net/transport/http_request.h"));
    QVERIFY(request.contains(QStringLiteral("struct HttpRequest")));
    QVERIFY(request.contains(QStringLiteral("RedirectPolicy redirectPolicy")));
    QVERIFY(request.contains(QStringLiteral("RefererMode referer")));
    QVERIFY(request.contains(QStringLiteral("RttMode rtt")));
}

QTEST_GUILESS_MAIN(EndpointTest)

#include "tst_endpoints.moc"
