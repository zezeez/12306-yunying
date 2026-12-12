#include "net/support/supportclient.h"
#include "net/transport/httptransport.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"
#include "core/domain/station_directory.h"
#include "core/protocol/request_params.h"
#include "net/common/endpoints.h"
#include "core/domain/station_name_version.h"

#include <QFile>
#include <QNetworkReply>
#include <QUrl>
#include "net/transport/httptransport.h"

using net::http::HttpRequest;

bool SupportClient::requireNetworkThread(const char *entry) const
{
    return ProtocolClient::requireNetworkThread(this, entry, "SupportClient");
}

void SupportClient::getStationNameTxt()
{
    if (!requireNetworkThread("getStationNameTxt")) {
        return;
    }
    QUrl url(_(STATIONNAMEURL STATIONNAMEVERSION));

    http().send(HttpRequest::get(url), [this](QNetworkReply *reply_) { getStationNameTxtReply(reply_); });
}

void SupportClient::getStationNameTxtReply(QNetworkReply *reply)
{
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        return;
    }
    QByteArray text = reply->readAll();

    if (!text.isEmpty()) {
        // 正文在这里就解析成值类型：界面只拿结果，不再反向回灌码表。
        emit stationNamesReceived(parseStationDirectory(text));
        const QString fileName = m_session.stationNameFilePath();
        if (!QFile::exists(fileName)) {
            saveStationNameFile(fileName, text);
        }
    }
}

void SupportClient::saveStationNameFile(const QString &fileName, const QByteArray &text)
{
    QFile file(fileName);

    if (file.open(QFile::WriteOnly)) {
        file.write(text);
        file.close();
    } else {
        logMessage(core::logLine() << "Could not open file " << file.fileName() << " to write");
    }
}

void SupportClient::sendWxNotify(const QString &sendKey, const QString &msg)
{
    if (!requireNetworkThread("sendWxNotify")) {
        return;
    }
    QUrl url(_("https://sctapi.ftqq.com/") + sendKey + _(".send"));
    ReqParam param;
    param.put(_("title"), core::Encoded(_("云映状态通知").toUtf8().toPercentEncoding()));
    param.put(_("desp"), core::Encoded(msg.toUtf8().toPercentEncoding()));
    param.put(_("short"), core::Encoded(_("您有一条需要关注的消息").toUtf8().toPercentEncoding()));
    http().send(HttpRequest::anonymousPost(url, param), [this](QNetworkReply *reply_) { sendWxNotifyReply(reply_); });
}

void SupportClient::sendWxNotifyReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        logMessage(_("消息发送失败：未知原因"));
        return;
    }

    // 回执在 net 层解包成 core::WxNotifyReply：界面不再自己摸 "data" → "errno"。
    emit wxNotifyReplyReceived(core::WxNotifyReply::parse(varMap));
}

void SupportClient::queryWxNotifyStatus(const QString &pushId, const QString &readKey)
{
    if (!requireNetworkThread("queryWxNotifyStatus")) {
        return;
    }
    QUrl url(_("https://sctapi.ftqq.com/push?id=") + pushId + _("&readkey=") + readKey);
    http().send(HttpRequest::anonymousGet(url), [this](QNetworkReply *reply_) { queryWxNotifyStatusReply(reply_); });
}

void SupportClient::queryWxNotifyStatusReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        logMessage(_("消息发送失败：未知原因"));
        return;
    }
    // 状态在 net 层解包成 core::WxNotifyStatus（wxstatus 那层 JSON 也在这里解）。
    emit wxNotifyStatusReceived(core::WxNotifyStatus::parse(varMap));
}

SupportClient::SupportClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                             SessionData &session)
    : ISupportService()
    , net::ProtocolClient(http, metrics, log)
    , m_session(session)
{
    // 这三个类型要跨线程送到界面线程：排队连接必须先注册过。
    qRegisterMetaType<core::WxNotifyReply>("core::WxNotifyReply");
    qRegisterMetaType<core::WxNotifyStatus>("core::WxNotifyStatus");
    qRegisterMetaType<core::UpdateInfo>("core::UpdateInfo");
    qRegisterMetaType<StationDirectory>("StationDirectory");
    qRegisterMetaType<net::MidStationNotice>("net::MidStationNotice");
}

void SupportClient::publishStationNames(const QByteArray &data)
{
    // QueryTicket 从本地缓存读出来的正文也走同一条解析路径。
    emit stationNamesReceived(parseStationDirectory(data));
}

void SupportClient::publishNotification(const net::MidStationNotice &notice, const QUrl &url)
{
    emit midStationNotificationReady(notice, url);
}
