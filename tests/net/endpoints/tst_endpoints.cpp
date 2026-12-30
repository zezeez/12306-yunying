#include <QtTest/QtTest>

#include <QFile>
#include <QIODevice>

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
    void midStationNotificationUsesOuterValueObject();
    void httpTransportHasSingleSendEntry();
    void coreHasNoTableLayoutOrGodHeader();
    void protocolConstantsStayOutOfUi();
    void saleTimeEndpointsUseWwwHost();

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
    const int start = static_cast<int>(source.indexOf(signature));
    if (start < 0) {
        return QString();
    }
    const int end = static_cast<int>(source.indexOf(QStringLiteral("\n}\n"), start));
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
    // 上限值在请求值类型里，跟随判定在重放策略里，"是否已超限"的判定在 core
    // （分类规则只有一份，生产路径与单测锁同一个函数）。三个位置缺一不可。
    const QString policy = readSource(QStringLiteral("../../../include/net/transport/http_request.h"));
    QVERIFY(policy.contains(QStringLiteral("kMaxRedirects = 5")));

    const QString replayer = readSource(QStringLiteral("../../../src/net/transport/redirect_replayer.cpp"));
    QVERIFY(replayer.contains(QStringLiteral("count < kMaxRedirects")));

    // 超限判定归 core::classifyReply：传输层只负责把事实采上来，
    // 不再自己判一次（两处各判一次必然会分叉）。
    const QString core = readSource(QStringLiteral("../../../src/core/protocol/http_reply.cpp"));
    QVERIFY(core.contains(QStringLiteral("facts.redirectCount >= facts.maxRedirects")));

    // 传输层不得再有第二份超限判定。
    const QString classifier = readSource(QStringLiteral("../../../src/net/transport/reply_classifier.cpp"));
    QVERIFY2(!classifier.contains(QStringLiteral("redirectCount >= kMaxRedirects")),
             "超限判定出现了第二份：应只在 core::classifyReply 里");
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

// B10 回归防护：onStationTicketReply 必须把事实写回调用方传入的 notice。
// 曾经在函数内重新声明同名局部变量，解析结果写进了局部变量，外层判断为空，
// midStationNotificationReady 永远不发（编译只剩一个 unused-parameter warning）。
void EndpointTest::midStationNotificationUsesOuterValueObject()
{
    const QString impl = readSource(QStringLiteral("../../../src/net/query/midstation.cpp"));
    QVERIFY(!impl.isEmpty());
    const QString body = functionBody(
        impl, QStringLiteral("int MidTrainQuery::onStationTicketReply"));
    QVERIFY(!body.isEmpty());
    QVERIFY2(!body.contains(QStringLiteral("net::MidStationNotice notice;")),
             "不得重新声明 notice 遮蔽形参");
    QVERIFY(body.contains(QStringLiteral("notice.trainCode")));
    QVERIFY(body.contains(QStringLiteral("notice.midStation")));
    QVERIFY(impl.contains(QStringLiteral("m_publishNotification(notice")));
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

// P2 问题 7：core 不得知道自己的数据在表格里排第几列，也不得知道界面此刻在不在抢票。
// data_types.h 这个 god header 拆掉后不许复活。
void EndpointTest::coreHasNoTableLayoutOrGodHeader()
{
    // 拆掉的头不许回来。
    for (const QString &retired : {QStringLiteral("../../../include/core/domain/data_types.h"),
                                   QStringLiteral("../../../include/core/domain/app_constants.h")}) {
        const QString path = QFINDTESTDATA(retired);
        QVERIFY2(path.isEmpty(), qPrintable(QStringLiteral("已退役的头又回来了: %1").arg(retired)));
    }

    // core 的行模型只说"哪个价格档位"，不知道"第几列"。
    const QString row = readSource(QStringLiteral("../../../include/core/selection/train_row.h"));
    QVERIFY(!row.isEmpty());
    QVERIFY(row.contains(QStringLiteral("core::PriceBucket bucket")));
    QVERIFY(!row.contains(QStringLiteral("TrainTableColumnEnum")));
    QVERIFY(!row.contains(QStringLiteral("int column")));
    // 界面瞬时状态也不许再进 core：改成显式的"这次要不要"。
    // 只匹配字段声明形式，免得注释里提到旧名字就误报。
    QVERIFY(!row.contains(QStringLiteral("bool grabMode")));
    QVERIFY(!row.contains(QStringLiteral("bool flowBusy")));
    QVERIFY(!row.contains(QStringLiteral("computeExtras")));
    QVERIFY(row.contains(QStringLiteral("bool wantExtras")));
    QVERIFY(row.contains(QStringLiteral("bool wantBookableCount")));

    // 列枚举搬到 app 层，且 core 不再包含它。
    const QString columns = readSource(QStringLiteral("../../../include/app/views/traintablecolumn.h"));
    QVERIFY(!columns.isEmpty());
    QVERIFY(columns.contains(QStringLiteral("enum TrainTableColumnEnum")));
    QVERIFY(columns.contains(QStringLiteral("int columnOfPriceBucket(core::PriceBucket bucket)")));
}

// P2 问题 8：协议常量（端点、密钥）不得漏进界面层与请求值类型头。
void EndpointTest::protocolConstantsStayOutOfUi()
{
    // 请求值类型头只需要 User-Agent，不该把整张端点表拖进来。
    const QString request = readSource(QStringLiteral("../../../include/net/transport/http_request.h"));
    QVERIFY(!request.isEmpty());
    QVERIFY(!request.contains(QStringLiteral("net/common/endpoints.h")));
    QVERIFY(request.contains(QStringLiteral("net/common/useragent.h")));

    // 端点表里不该再留着无人引用的枚举值宏：证件类型、票类别、乘客类别。
    // 只匹配宏定义本身（注释里提到旧名字不算）。
    const QString endpoints = readSource(QStringLiteral("../../../include/net/common/endpoints.h"));
    QVERIFY(!endpoints.isEmpty());
    for (const QString &macro : {QStringLiteral("#define CARDTWO"), QStringLiteral("#define CARDONE"),
                                QStringLiteral("#define CARDPASSPORD"), QStringLiteral("#define TICKETADULT"),
                                QStringLiteral("#define PASSENGERADULT")}) {
        QVERIFY2(!endpoints.contains(macro),
                 qPrintable(QStringLiteral("协议枚举宏已改为领域枚举，不该留在端点头: %1").arg(macro)));
    }

    // 界面层不得直接包含协议端点表。
    for (const QString &uiFile :
         {QStringLiteral("../../../src/app/shell/mainwindow.cpp"),
          QStringLiteral("../../../src/app/views/dialogs/logindialog.cpp"),
          QStringLiteral("../../../src/app/views/dialogs/seattypedialog.cpp"),
          QStringLiteral("../../../src/app/views/dialogs/settingdialog.cpp")}) {
        const QString source = readSource(uiFile);
        QVERIFY(!source.isEmpty());
        QVERIFY2(!source.contains(QStringLiteral("net/common/endpoints.h")),
                 qPrintable(QStringLiteral("界面层直接包含了协议端点表: %1").arg(uiFile)));
    }

    // SM4 密钥归 core/protocol：网络层与平台层共用一份，core/domain 不再背着它。
    const QString sm4 = readSource(QStringLiteral("../../../include/core/protocol/sm4key.h"));
    QVERIFY(!sm4.isEmpty());
    QVERIFY(sm4.contains(QStringLiteral("SM4_KEY_SECRET")));
}

// 起售查询（/index/otn/index12306/*）在 kyfw.12306.cn 上已整体 404，
// 12306 官网 sale_time.html 的 dynimic_url_path_ie 指向 www.12306.cn。
// 锁住这三个宏的域名，防止端点表退回 kyfw 造成起售查询全线 http-status-error / fatal。
void EndpointTest::saleTimeEndpointsUseWwwHost()
{
    const QString endpoints = readSource(QStringLiteral("../../../include/net/common/endpoints.h"));
    QVERIFY(!endpoints.isEmpty());
    QVERIFY(endpoints.contains(QStringLiteral("#define WWWBASEURL \"https://www.12306.cn\"")));

    for (const QString &macro : {QStringLiteral("QUERYALLCACHESALETIME"),
                                 QStringLiteral("QUERYSCNAME"),
                                 QStringLiteral("QUERYLCTIME")}) {
        const QString expected = QStringLiteral("#define %1 WWWBASEURL ").arg(macro);
        bool found = false;
        for (const QString &line : endpoints.split(QLatin1Char('\n'))) {
            if (line.startsWith(expected)) {
                found = true;
                break;
            }
        }
        QVERIFY2(found, qPrintable(QStringLiteral("起售端点应使用 WWWBASEURL: %1").arg(macro)));
    }
}

QTEST_GUILESS_MAIN(EndpointTest)

#include "tst_endpoints.moc"
