#include "net/transport/httptransport.h"
#include "core/domain/literals.h"
#include "net/common/endpoints.h"
#include "net/cdn/cdnproxy.h"
#include "net/transport/limitedfilewriter.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>

namespace {

// 延迟构造：QUrl 的静态初始化可能抛异常，放到首次调用时由运行时接管。
const QUrl &loginPage()
{
    static const QUrl url(_("https://kyfw.12306.cn/otn/resources/login.html"));
    return url;
}

} // namespace

HttpTransport::HttpTransport(NetMetrics &metrics, core::LogBus &log,
                             net::cdn::Runtime *cdnRuntime)
    : net::EventClient(metrics, log)
    , networkAdapter(&log, cdnRuntime)
    , m_referer(loginPage())
    , m_rtt(metrics, &metrics)
    , m_redirect(m_rtt, &log)
    , m_classifier(metrics, log, m_rtt)
{
    // 重放由策略对象决定目标，真正发请求仍回到唯一的 send() 入口。
    m_redirect.setResender([this](const net::http::HttpRequest &request,
                                  const NetworkAdapter::ReplyHandler &handler) {
        return send(request, handler);
    });
}

void HttpTransport::setRedirectTargetAllowed(RedirectTargetAllowed predicate)
{
    m_redirect.setTargetAllowed(std::move(predicate));
}

HttpTransport::~HttpTransport() = default;

QNetworkReply *HttpTransport::send(const net::http::HttpRequest &request,
                                    const ReplyHandler &business)
{
    using namespace net::http;

    QNetworkRequest netRequest;
    netRequest.setUrl(request.url);
    netRequest.setTransferTimeout(request.transferTimeoutMs);
    // 关闭 QNAM 的自动跟随：它对 POST 的 301/302/303 会降级成 GET 并丢掉 body，
    // 且不受我们的重放次数上限约束。所有 3xx 统一由 RedirectReplayer 处理。
    netRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                            QNetworkRequest::ManualRedirectPolicy);
    netRequest.setAttribute(QNetworkRequest::User, request.redirectPolicy.queryType);
    netRequest.setAttribute(kRedirectCountAttr, request.redirectPolicy.redirectCount);

    // Referer 只从页面基准生成，不随请求改写共享状态。
    if (request.referer == RefererMode::Page) {
        m_referer.apply(networkAdapter, netRequest, request.url, request.cookies);
    }
    for (const Header &header : request.headers) {
        netRequest.setRawHeader(header.first.toLatin1(), header.second.toLatin1());
    }

    // P3-5：下载reply的收尾（flush+close）与业务handler放在同一个调用栈里，
    // 且严格排在handler之前。不能依赖 reply::finished —— Qt 会先派发
    // QNAM::finished（业务handler），此时文件还开着。
    auto fileWriter = std::make_shared<QPointer<net::LimitedFileWriter>>();
    const NetworkAdapter::ReplyHandler wrapped =
        withFileFinalizer(m_redirect.wrap(request, business), fileWriter);
    QNetworkReply *reply = nullptr;
    if (request.method == Method::Post) {
        reply = networkAdapter.post(netRequest, request.body, wrapped, request.cookies);
    } else {
        reply = networkAdapter.get(netRequest, wrapped, request.cookies);
    }
    // 把这一跳的活动 reply 交给句柄。重定向重放会带着同一个 handle 再次进
    // send()，于是句柄始终指向真正还在跑的 reply；取消时 abort 到当前 hop。
    if (request.handle) {
        request.handle->setActiveReply(reply);
    }
    m_rtt.start(reply, request.rtt);
    if (!request.downloadToPath.isEmpty()) {
        attachFileWriter(reply, request, fileWriter);
    }
    return reply;
}

NetworkAdapter::ReplyHandler HttpTransport::withFileFinalizer(
    const NetworkAdapter::ReplyHandler &handler,
    std::shared_ptr<QPointer<net::LimitedFileWriter>> writer)
{
    return [handler, writer](QNetworkReply *reply) {
        if (writer && *writer) {
            (*writer)->closeFile();
        }
        if (handler) {
            handler(reply);
        }
    };
}

void HttpTransport::attachFileWriter(
    QNetworkReply *reply, const net::http::HttpRequest &request,
    const std::shared_ptr<QPointer<net::LimitedFileWriter>> &writerSlot)
{
    // 设备挂在 reply 下：reply 析构时一起销毁，不会出现悬空。
    auto *writer = new net::LimitedFileWriter(request.downloadToPath, request.downloadMaxBytes, reply);
    if (writerSlot) {
        *writerSlot = writer;
    }
    if (!writer->openForWrite()) {
        writer->deleteLater();
        reply->abort();
        return;
    }
    // 只有 200 的响应体才是下载物：重定向提示与错误页必须丢掉，
    // 否则文件里会混进别的东西，摘要必然对不上。
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, writer]() {
        const QByteArray chunk = reply->readAll();
        if (chunk.isEmpty()) {
            return;
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200) {
            return;
        }
        if (writer->write(chunk) != chunk.size()) {
            // 写失败：超过大小上限，或磁盘写入出错。中止传输，不留半截文件。
            reply->abort();
        }
    });
    // P3-5：不能在这里再挂 reply::finished —— Qt 内部先派发 QNAM::finished
    // （业务handler），业务可能在文件仍打开时 QFile::remove。真正的关闭在
    // send() 的 handler 包装层完成，且严格先于业务handler。
}

void HttpTransport::abortAll()
{
    m_rtt.abortAll();
    networkAdapter.abortAllReplies();
}

void HttpTransport::clearConnectionCache()
{
    networkAdapter.clearConnectionCache();
}

int HttpTransport::pendingRttCount() const
{
    return m_rtt.pendingCount();
}

void HttpTransport::resetRefererUrl()
{
    m_referer.reset();
}

bool HttpTransport::captureAnonymousSession()
{
    return networkAdapter.captureAnonymousSession();
}

QByteArray HttpTransport::anonymousSessionId() const
{
    return networkAdapter.anonymousSessionId();
}

void HttpTransport::clearAnonymousSession()
{
    networkAdapter.clearAnonymousSession();
}

core::ReplyResult HttpTransport::checkResult(QNetworkReply *reply)
{
    return m_classifier.classify(reply);
}

core::ReplyResult HttpTransport::checkReplyOk(QNetworkReply *reply)
{
    return checkResult(reply);
}

core::ReplyResult HttpTransport::replyIsOk(QNetworkReply *reply, QVariantMap &varMap)
{
    return m_classifier.parseJson(reply, varMap);
}

void HttpTransport::ignoreReply(QNetworkReply *reply)
{
    (void)checkReplyOk(reply);
}
