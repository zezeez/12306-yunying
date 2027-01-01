#include "net/support/supportclient.h"
#include "net/transport/httptransport.h"
#include "core/session/sessiondata.h"
#include "core/log/log_bus.h"
#include "core/domain/literals.h"
#include "core/domain/station_directory.h"
#include "core/protocol/request_params.h"
#include "core/protocol/webhook.h"
#include "net/common/endpoints.h"
#include "net/common/useragent.h"
#include "net/net_meta_types.h"
#include "core/domain/station_name_version.h"

#include <QFile>
#include <QSaveFile>
#include <QFutureWatcher>
#include <QNetworkReply>
#include <QThreadPool>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

using net::http::HttpRequest;

namespace {
// 解析与落盘都在本模块专属线程池内完成；结果按值经 QFutureWatcher 送回网络线程。
struct StationParseResult
{
    StationDirectory dir;
    bool saved = true;
};
} // namespace

bool SupportClient::requireNetworkThread(const char *entry) const
{
    return ProtocolClient::requireNetworkThread(this, entry, "SupportClient");
}

void SupportClient::getStationNameTxt()
{
    if (!requireNetworkThread("getStationNameTxt")) {
        return;
    }
    if (m_stationNameFetching) {
        return;
    }
    m_stationNameFetching = true;
    QUrl url(_(STATIONNAMEURL STATIONNAMEVERSION));

    http().send(HttpRequest::get(url), [this](QNetworkReply *reply_) { getStationNameTxtReply(reply_); });
}

void SupportClient::getStationNameTxtReply(QNetworkReply *reply)
{
    // 单飞标记在任意回包终态都复位，坏缓存才能触发重下。
    m_stationNameFetching = false;
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        const QString reason = replyCheck.detail.isEmpty()
            ? _("车站目录下载失败，请检查网络后重试") : replyCheck.detail;
        logMessage(reason, core::LogBus::LevelError);
        emit stationNamesFetchFailed(reason);
        return;
    }
    QByteArray text = reply->readAll();

    if (text.isEmpty()) {
        const QString reason = _("车站目录下载失败：响应内容为空，请稍后重试");
        logMessage(reason, core::LogBus::LevelError);
        emit stationNamesFetchFailed(reason);
        return;
    }
    // 整表解析 + 建目录写盘不能在回包线程（网络线程）同步执行：
    // 会阻塞协议定时器与跨域回包。挪到线程池工作线程：解析与写盘都在那里完成。
    //
    // 结果送回网络线程改用 QFutureWatcher（工程既有的同类范式，见 UpgradeManager
    // 的安装回调）：watcher 以 this 为父、随本对象一起在网络线程析构，Qt 会在析构时
    // 自动断开与 future 的连接——回包/解析再迟到也只是找不到 watcher，绝不会悬空 emit。
    // finished 信号在 watcher 所属线程（网络线程）触发，正好满足 emitStationNames 的
    // 线程契约。旧写法在网络线程建 QPointer、在工作线程拷贝/析构其副本、再投到 qApp
    // （界面线程）emit，既踩了 QPointer guard 链表的跨线程数据竞争，又发错了线程。
    const QString fileName = m_session.stationNameFilePath();
    const bool shouldSave = !QFile::exists(fileName);

    // 解析结果由 QFutureWatcher 携带，本对象析构时自动断开；工作线程只碰值对象
    // （text / fileName / shouldSave），不捕获裸 LogBus* 或 this。
    auto *watcher = new QFutureWatcher<StationParseResult>(this);
    connect(watcher, &QFutureWatcher<StationParseResult>::finished, this,
            [this, watcher, fileName]() {
                const StationParseResult parsed = watcher->result();
                watcher->deleteLater();
                if (!parsed.saved) {
                    logMessage(QStringLiteral("Could not commit station directory cache ")
                                   + fileName, core::LogBus::LevelError);
                }
                // 坏响应（限流页/维护页）不发布空目录，避免覆盖已有效果。
                if (!parsed.dir.isEmpty()) {
                    emitStationNames(parsed.dir);
                } else {
                    const QString reason = _("车站目录解析失败：响应不是有效站名表，请稍后重试");
                    logMessage(reason, core::LogBus::LevelError);
                    emit stationNamesFetchFailed(reason);
                }
            });
    watcher->setFuture(QtConcurrent::run(&m_workPool, [text, fileName, shouldSave]() {
        StationParseResult parsed;
        parsed.dir = parseStationDirectory(text);
        // 解析并校验目录非空后才原子落盘；坏响应绝不写入缓存。
        if (shouldSave && !parsed.dir.isEmpty()) {
            parsed.saved = SupportClient::saveStationNameFile(fileName, text);
        }
        return parsed;
    }));
}

void SupportClient::emitStationNames(const StationDirectory &dir)
{
    // 只在本对象所属线程（网络线程）被调用：信号经 QueuedConnection 过界面。
    emit stationNamesReceived(dir);
}

bool SupportClient::saveStationNameFile(const QString &fileName, const QByteArray &text)
{
    // QSaveFile 临时文件 + commit 原子替换；写盘失败/截断不会留下半截缓存。
    QSaveFile file(fileName);
    if (!file.open(QFile::WriteOnly)) {
        return false;
    }
    if (file.write(text) != text.size() || !file.commit()) {
        file.cancelWriting();
        return false;
    }
    return true;
}

void SupportClient::sendWxNotify(const QString &sendKey, const QString &msg,
                                 quint64 requestId)
{
    if (!requireNetworkThread("sendWxNotify")) {
        return;
    }
    m_wxSend.set(requestId);
    QUrl url(_("https://sctapi.ftqq.com/") + sendKey + _(".send"));
    ReqParam param;
    param.put(_("title"), core::Encoded(_("云映状态通知").toUtf8().toPercentEncoding()));
    param.put(_("desp"), core::Encoded(msg.toUtf8().toPercentEncoding()));
    param.put(_("short"), core::Encoded(_("您有一条需要关注的消息").toUtf8().toPercentEncoding()));
    http().send(HttpRequest::anonymousPost(url, param),
                [this, requestId](QNetworkReply *reply_) { sendWxNotifyReply(reply_, requestId); });
}

void SupportClient::sendWxNotifyReply(QNetworkReply *reply, quint64 requestId)
{
    if (m_wxSend.isStale(requestId)) {
        return;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const QString reason = replyCheck.detail.isEmpty()
                                   ? _("消息发送失败：未知原因")
                                   : _("消息发送失败：") + replyCheck.detail;
        logMessage(reason);
        core::WxNotifyReply failure;
        failure.requestId = requestId;
        failure.errorCode = -1;
        failure.errorText = reason;
        emit wxNotifyReplyReceived(failure);
        return;
    }

    // 回执在 net 层解包成 core::WxNotifyReply：界面不再自己摸 "data" → "errno"。
    // 请求号来自发起时冻结的闭包，不是当前成员值，旧回包不会被贴上新一轮的号。
    core::WxNotifyReply result = core::WxNotifyReply::parse(varMap);
    result.requestId = requestId;
    emit wxNotifyReplyReceived(result);
}

void SupportClient::queryWxNotifyStatus(const QString &pushId, const QString &readKey,
                                        quint64 requestId)
{
    if (!requireNetworkThread("queryWxNotifyStatus")) {
        return;
    }
    m_wxStatus.set(requestId);
    QUrl url(_("https://sctapi.ftqq.com/push?id=") + pushId + _("&readkey=") + readKey);
    http().send(HttpRequest::anonymousGet(url),
                [this, requestId](QNetworkReply *reply_) { queryWxNotifyStatusReply(reply_, requestId); });
}

void SupportClient::queryWxNotifyStatusReply(QNetworkReply *reply, quint64 requestId)
{
    if (m_wxStatus.isStale(requestId)) {
        return;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const QString reason = replyCheck.detail.isEmpty()
                                   ? _("消息发送失败：未知原因")
                                   : _("消息发送失败：") + replyCheck.detail;
        logMessage(reason);
        core::WxNotifyStatus failure;
        failure.requestId = requestId;
        failure.errorCode = -1;
        failure.errorText = reason;
        emit wxNotifyStatusReceived(failure);
        return;
    }
    // 状态在 net 层解包成 core::WxNotifyStatus（wxstatus 那层 JSON 也在这里解）。
    core::WxNotifyStatus result = core::WxNotifyStatus::parse(varMap);
    result.requestId = requestId;
    emit wxNotifyStatusReceived(result);
}

void SupportClient::sendWebhook(const QString &url, const QByteArray &payload,
                                quint64 requestId)
{
    if (!requireNetworkThread("sendWebhook")) {
        return;
    }
    // 裸匿名 JSON POST：不带 Cookie/Referer，不计入 RTT 样本，自带 UA。
    HttpRequest request;
    request.method = net::http::Method::Post;
    request.url = QUrl(url);
    request.body = payload;
    request.cookies = net::http::CookieScope::None;
    request.referer = net::http::RefererMode::None;
    request.rtt = net::http::RttMode::Skip;
    request.headers = {
        {QStringLiteral("Content-Type"), QStringLiteral("application/json; charset=UTF-8")},
        {QStringLiteral("User-Agent"), QStringLiteral(USERAGENT)},
    };
    http().send(request,
                [this, requestId](QNetworkReply *reply_) { sendWebhookReply(reply_, requestId); });
}

void SupportClient::sendWebhookReply(QNetworkReply *reply, quint64 requestId)
{
    core::WebhookReply result;
    result.requestId = requestId;
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    result.ok = replyCheck.isOk();
    result.httpStatus = replyCheck.httpStatus;
    if (!result.ok) {
        result.errorText = replyCheck.detail.isEmpty()
                               ? _("Webhook 请求失败，未收到有效响应")
                               : replyCheck.detail;
    }
    emit webhookReplyReceived(result);
}

SupportClient::SupportClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                             SessionData &session)
    : ISupportService()
    , net::ProtocolClient(http, metrics, log)
    , m_session(session)
{
    m_workPool.setMaxThreadCount(2);
    // 通知/升级/站名目录等载荷的元类型统一在 net::registerNetMetaTypes() 注册。
    net::registerNetMetaTypes();
}

SupportClient::~SupportClient()
{
    // 只等待本模块专属线程池（最多 3s），不触碰全局线程池里的升级/安装任务。
    // QFutureWatcher 以 this 为父，析构时自动断开，迟到结果不会回调已析构对象。
    m_workPool.waitForDone(3000);
}

void SupportClient::publishStationNamesFromFile(const QString &filePath)
{
    // 与远端 getStationNameTxtReply 共用同一条异步路径：读盘 + 整表解析都在线程池
    // 工作线程完成，finished 回到本对象所属的网络线程再 emit，不阻塞协议定时器。
    if (!requireNetworkThread("publishStationNamesFromFile")) {
        return;
    }

    auto *watcher = new QFutureWatcher<StationDirectory>(this);
    connect(watcher, &QFutureWatcher<StationDirectory>::finished, this,
            [this, watcher, filePath]() {
                const StationDirectory dir = watcher->result();
                watcher->deleteLater();
                if (!dir.isEmpty()) {
                    emitStationNames(dir);
                } else {
                    // 坏缓存/截断文件视为缓存缺失，删掉并触发重新下载自愈。
                    QFile::remove(filePath);
                    emit stationCacheInvalidated();
                }
            });
    watcher->setFuture(QtConcurrent::run(&m_workPool, [filePath]() -> StationDirectory {
        QFile file(filePath);
        if (!file.open(QFile::ReadOnly)) {
            return StationDirectory();
        }
        return parseStationDirectory(file.readAll());
    }));
}

void SupportClient::publishNotification(const net::MidStationNotice &notice, const QUrl &url)
{
    emit midStationNotificationReady(notice, url);
}
