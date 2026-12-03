#include "net/support/supportclient.h"
#include "net/transport/httptransport.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"
#include "core/protocol/request_params.h"
#include "net/common/endpoints.h"

#include <QFile>
#include <QNetworkReply>
#include <QUrl>
#include "net/transport/httptransport.h"

using net::http::HttpRequest;

void SupportClient::getStationNameTxt()
{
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
        emit stationNamesReceived(text);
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
        qWarning() << "Could not open file " << file.fileName() << " to write";
    }
}

void SupportClient::sendWxNotify(const QString &sendKey, const QString &msg)
{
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

    emit wxNotifyReplyReceived(varMap);
}

void SupportClient::queryWxNotifyStatus(const QString &pushId, const QString &readKey)
{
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
    emit wxNotifyStatusReceived(varMap);
}

SupportClient::SupportClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                             SessionData &session)
    : ISupportService()
    , net::ProtocolClient(http, metrics, log)
    , m_session(session)
{
}

void SupportClient::publishStationNames(const QByteArray &data)
{
    emit stationNamesReceived(data);
}

void SupportClient::publishNotification(const QString &title, const QString &message,
                                        const QString &icon, const QString &url)
{
    emit midStationNotificationRequested(title, message, icon, url);
}
