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
    void redirectsAreCapped();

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
    const QString body = functionBody(readSource(QStringLiteral("../../../src/net/orderflow/orderflow_requests.cpp")),
                                      QStringLiteral("bool OrderFlowImpl::confirmSingle()"));
    QVERIFY(!body.isEmpty());
    QVERIFY(body.contains(QStringLiteral("QStringLiteral(CONFIRMSINGLE)")));
    QVERIFY(!body.contains(QStringLiteral("CONFIRMSINGLEFORQUEUE")));
}

void EndpointTest::confirmSingleForQueueUsesQueueEndpoint()
{
    const QString body = functionBody(readSource(QStringLiteral("../../../src/net/orderflow/orderflow_requests.cpp")),
                                      QStringLiteral("bool OrderFlowImpl::confirmSingleForQueue()"));
    QVERIFY(!body.isEmpty());
    QVERIFY(body.contains(QStringLiteral("QStringLiteral(CONFIRMSINGLEFORQUEUE)")));
}

void EndpointTest::redirectsAreCapped()
{
    // 重定向必须封顶，否则被 302 循环拖死（也曾经把 302 的 body 当业务 JSON 解析）。
    const QString source = readSource(QStringLiteral("../../../src/net/transport/httptransport.cpp"));
    QVERIFY(!source.isEmpty());
    QVERIFY(source.contains(QStringLiteral("kMaxRedirects")));
    QVERIFY(source.contains(QStringLiteral("redirectCount >= kMaxRedirects")));
}

QTEST_GUILESS_MAIN(EndpointTest)

#include "tst_endpoints.moc"
