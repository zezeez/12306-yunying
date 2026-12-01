#include "net/supportclient.h"
#include "net/nethelper.h"
#include "core/domain/literals.h"
#include "core/net/request_params.h"
#include "12306.h"

SupportClient::~SupportClient()
{
    for (int i = 0; i < tempFilesList.size(); i++) {
        delete tempFilesList[i].first;
    }
    tempFilesList.clear();
}

void SupportClient::addTempFile(QTemporaryFile *file, int timeoutMs)
{
    tempFilesList.append(std::pair<QTemporaryFile *, int>(file, timeoutMs));
}

#include <QFile>
#include <QNetworkReply>
#include <QUrl>
#include "net/httptransport.h"

void SupportClient::getStationNameTxt()
{
    QUrl url(_(STATIONNAMEURL STATIONNAMEVERSION));

    owner.http().get(url, [this](QNetworkReply *reply_) { getStationNameTxtReply(reply_); });
}

void SupportClient::getStationNameTxtReply(QNetworkReply *reply)
{
    if (owner.http().checkReplyOk(reply) < 0) {
        return;
    }
    QByteArray text = reply->readAll();

    if (!text.isEmpty()) {
        owner.events()->stationNamesReceived(text);
        const QString fileName = owner.sessionData().stationNameFilePath();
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
    owner.http().anyPost(url, param, [this](QNetworkReply *reply_) { sendWxNotifyReply(reply_); });
}

void SupportClient::sendWxNotifyReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        owner.logMessage(_("消息发送失败：未知原因"));
        return;
    }

    emit wxNotifyReplyReceived(varMap);
}

void SupportClient::queryWxNotifyStatus(const QString &pushId, const QString &readKey)
{
    QUrl url(_("https://sctapi.ftqq.com/push?id=") + pushId + _("&readkey=") + readKey);
    owner.http().anyGet(url, [this](QNetworkReply *reply_) { queryWxNotifyStatusReply(reply_); });
}

void SupportClient::queryWxNotifyStatusReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        owner.logMessage(_("消息发送失败：未知原因"));
        return;
    }
    emit wxNotifyStatusReceived(varMap);
}

SupportClient::SupportClient(NetHelper &owner)
    : ISupportService(&owner), owner(owner)
{
}
