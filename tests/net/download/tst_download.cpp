#include <QtTest>

#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include "core/log/log_bus.h"
#include "net/common/netmetrics.h"
#include "net/transport/httptransport.h"
#include "net/transport/limitedfilewriter.h"

using net::http::HttpRequest;

// 更新包下载的落盘路径。
//
// 失效场景：把整包 readAll 进内存，再跨线程传一次同样大小的字节，接收方还要再写一遍盘：
// 峰值内存是包大小的两倍，而且没有任何上限——异常服务端能把客户端的内存吃光。
//
// 现在传输层直接流式写盘。这里守住三件事：
//   * 200 的响应体原样落盘，内存占用与包大小无关；
//   * 超过大小上限必须中止传输，不能收下一个超大包；
//   * 只有 200 的体才算下载物：重定向提示与错误页不能写进文件。
class DownloadServer : public QTcpServer
{
    Q_OBJECT
public:
    struct Response
    {
        int status = 200;
        QByteArray reason = QByteArray("OK");
        QByteArray location;
        QByteArray body;
    };

    explicit DownloadServer(QObject *parent = nullptr) : QTcpServer(parent) {}

    void enqueue(const Response &response) { m_responses.append(response); }

protected:
    void incomingConnection(qintptr handle) override
    {
        QTcpSocket *socket = new QTcpSocket(this);
        socket->setSocketDescriptor(handle);
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
            m_pending.append(socket->readAll());
            if (!m_pending.contains("\r\n\r\n")) {
                return;
            }
            m_pending.clear();

            Response response = m_responses.isEmpty() ? Response() : m_responses.takeFirst();
            QByteArray raw = "HTTP/1.1 " + QByteArray::number(response.status) + " " +
                             (response.reason.isEmpty() ? QByteArray("OK") : response.reason) + "\r\n";
            if (!response.location.isEmpty()) {
                raw += "Location: " + response.location + "\r\n";
            }
            raw += "Content-Type: application/octet-stream\r\n";
            raw += "Content-Length: " + QByteArray::number(response.body.size()) + "\r\n";
            raw += "Connection: close\r\n\r\n";
            raw += response.body;
            socket->write(raw);
            socket->disconnectFromHost();
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }

private:
    QList<Response> m_responses;
    QByteArray m_pending;
};

class DownloadTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void streamsBodyToDisk();
    void abortsWhenSizeLimitExceeded();
    void doesNotWriteErrorResponseBody();
    void writesOnlyFinalResponseAfterRedirect();
    void fileIsClosedBeforeBusinessHandler();

private:
    QTemporaryDir m_dir;
    QString m_outDir;
    int m_caseIndex = 0;
};

void DownloadTest::initTestCase()
{
    QVERIFY(m_dir.isValid());
}

void DownloadTest::init()
{
    m_outDir = QDir(m_dir.path()).filePath(QStringLiteral("case%1").arg(m_caseIndex++));
    QVERIFY(QDir().mkpath(m_outDir));
}

// 响应体原样落盘：字节完全一致，且不需要把整包读进内存。
void DownloadTest::streamsBodyToDisk()
{
    DownloadServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    // 128 KB，足够大到"整包进内存"不是小问题。
    QByteArray body(qsizetype(128) * 1024, 'x');
    for (int i = 0; i < body.size(); i += 997) {
        body[i] = char('0' + (i % 10));
    }
    server.enqueue({200, QByteArray("OK"), QByteArray(), body});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);

    const QString out = QDir(m_outDir).filePath(QStringLiteral("pkg.bin"));
    HttpRequest request = HttpRequest::anonymousGet(
        QUrl(QStringLiteral("http://127.0.0.1:%1/pkg").arg(server.serverPort())));
    request.downloadToPath = out;
    request.downloadMaxBytes = qint64(4) * 1024 * 1024;

    bool finished = false;
    // reply 在 handler 返回后就被 deleteLater() 了：错误状态必须在回调里取，
    // 回调外再碰它就是 use-after-free。
    QNetworkReply::NetworkError lastError = QNetworkReply::NoError;
    int lastStatus = 0;
    QNetworkReply *reply = http.send(request, [&](QNetworkReply *r) {
        lastError = r->error();
        lastStatus = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        finished = true;
    });
    QVERIFY(reply != nullptr);

    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QVERIFY(finished);
    // 正常下载不该带错误：下载器一上来就失败（写不进文件）也算失败。
    QCOMPARE(lastError, QNetworkReply::NoError);
    QCOMPARE(lastStatus, 200);

    QFile file(out);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), body);
}

// 超过大小上限必须中止：不能悄悄收下一个超大包。
void DownloadTest::abortsWhenSizeLimitExceeded()
{
    DownloadServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray(qsizetype(64) * 1024, 'y')});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);

    const QString out = QDir(m_outDir).filePath(QStringLiteral("pkg.bin"));
    HttpRequest request = HttpRequest::anonymousGet(
        QUrl(QStringLiteral("http://127.0.0.1:%1/pkg").arg(server.serverPort())));
    request.downloadToPath = out;
    request.downloadMaxBytes = 1024;  // 远小于实际体积

    bool finished = false;
    QNetworkReply::NetworkError lastError = QNetworkReply::NoError;
    QNetworkReply *reply = http.send(request, [&](QNetworkReply *r) {
        lastError = r->error();
        finished = true;
    });
    QVERIFY(reply != nullptr);

    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QVERIFY(finished);

    // 传输被中止：reply 带错误，不是静默收完。
    // 必须是"被我们主动中止"，不能是别的失败蒙混过关。
    QCOMPARE(lastError, QNetworkReply::OperationCanceledError);
    // 落盘的字节数不能超过上限。
    QFileInfo info(out);
    if (info.exists()) {
        QVERIFY(info.size() <= 1024);
    }
}

// 错误响应（404）的正文不是下载物：不能写进文件。
//
// 失效场景：是 readAll 之后交给上层判断——文件里混进错误页时，摘要必然对不上，
// 但磁盘上已经多了一个冒充更新包的文件。现在只有 200 的体才会落盘。
void DownloadTest::doesNotWriteErrorResponseBody()
{
    DownloadServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({404, QByteArray("Not Found"), QByteArray(), QByteArray("not a package")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);

    const QString out = QDir(m_outDir).filePath(QStringLiteral("pkg.bin"));
    HttpRequest request = HttpRequest::anonymousGet(
        QUrl(QStringLiteral("http://127.0.0.1:%1/pkg").arg(server.serverPort())));
    request.downloadToPath = out;
    request.downloadMaxBytes = qint64(1024) * 1024;

    bool finished = false;
    int lastStatus = 0;
    http.send(request, [&](QNetworkReply *r) {
        lastStatus = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        finished = true;
    });

    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QVERIFY(finished);
    // 确认服务端确实回了 404：这个用例才有意义。
    QCOMPARE(lastStatus, 404);

    QVERIFY(!QFile::exists(out));
}

// 重定向之后只有最终 200 的体落盘。
//
// 这里还顺带守住懒打开：第一个（302）响应不写文件，也就不会有"两个 writer
// 同时打开同一个路径"的窗口。
void DownloadTest::writesOnlyFinalResponseAfterRedirect()
{
    DownloadServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({302, QByteArray("Found"), QByteArray("/final"),
                    QByteArray("redirecting, please wait")});
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("the-real-package")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);
    // 本地 fake server：只对这条用例放宽重定向目标判定。
    http.setRedirectTargetAllowed([](const QUrl &) { return true; });

    const QString out = QDir(m_outDir).filePath(QStringLiteral("pkg.bin"));
    HttpRequest request = HttpRequest::anonymousGet(
        QUrl(QStringLiteral("http://127.0.0.1:%1/pkg").arg(server.serverPort())));
    request.downloadToPath = out;
    request.downloadMaxBytes = qint64(1024) * 1024;

    bool finished = false;
    http.send(request, [&](QNetworkReply *) { finished = true; });

    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QVERIFY(finished);

    QFile file(out);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("the-real-package"));
}

// 业务 handler 里要能立刻删掉刚下载的文件（更新失败清理就是这么做的）。
// Windows 上文件仍打开时 QFile::remove 会失败；失效场景：把 closeFile 挂在
// reply::finished，而 QNAM::finished（业务 handler）先派发，必然失败。
void DownloadTest::fileIsClosedBeforeBusinessHandler()
{
    DownloadServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.enqueue({200, QByteArray("OK"), QByteArray(), QByteArray("payload")});

    core::LogBus log;
    NetMetrics metrics;
    HttpTransport http(metrics, log);

    const QString out = QDir(m_outDir).filePath(QStringLiteral("pkg.bin"));
    HttpRequest request = HttpRequest::anonymousGet(
        QUrl(QStringLiteral("http://127.0.0.1:%1/pkg").arg(server.serverPort())));
    request.downloadToPath = out;
    request.downloadMaxBytes = qint64(1024) * 1024;

    bool finished = false;
    bool removedInHandler = false;
    http.send(request, [&](QNetworkReply *) {
        removedInHandler = QFile::exists(out) && QFile::remove(out);
        finished = true;
    });

    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QVERIFY(finished);
    QVERIFY2(removedInHandler, "文件必须在业务 handler 前 flush+close，否则 Windows 删除失败");
    QVERIFY(!QFile::exists(out));
}

QTEST_GUILESS_MAIN(DownloadTest)

#include "tst_download.moc"
