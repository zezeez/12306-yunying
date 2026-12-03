#include "net/support/supportclient.h"
#include "net/transport/httptransport.h"
#include "core/domain/literals.h"
#include "net/common/endpoints.h"
#include "version.h"

#include <QDateTime>
#include <QNetworkReply>
#include <QUrl>
#include "net/transport/httptransport.h"

using net::http::HttpRequest;


void SupportClient::checkUpdate()
{
    QString platform;
#if defined(Q_OS_WIN)
    platform = "Windows";
#elif defined(Q_OS_MACOS)
    platform = "MACOS";
#else
    platform = "Linux";
#endif
    QUrl url(_(CHECKUPDATEURL "?ver=%1&platform=%2")
                 .arg(THISVERSION, platform));
    http().send(HttpRequest::anonymousGet(url), [this](QNetworkReply *reply_) { checkUpdateReply(reply_); });
}

void SupportClient::checkUpdateReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        logMessage(_("检查更新失败"));
        return;
    }
    //qDebug() << varMap;
    emit updateInfoReceived(varMap);
}

void SupportClient::downloadFile(const QString &fileUrl)
{
    QUrl url(fileUrl);
    downloadReply = http().send(HttpRequest::anonymousGet(url), [this](QNetworkReply *reply_) { downloadFileReply(reply_); });
    if (downloadReply) {
        connect(downloadReply, &QNetworkReply::downloadProgress,
                this, &SupportClient::downloadProgress);
        emit downloadProgressInitialized(0, QDateTime::currentSecsSinceEpoch());
    }
}

void SupportClient::downloadFileReply(QNetworkReply *reply)
{
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        emit downloadFailed(reply->url());
        return;
    }

    emit downloadFinished(reply->url(), reply->readAll());
}

void SupportClient::downloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    emit downloadProgressUpdated(bytesReceived, bytesTotal);
}

void SupportClient::cancelDownload()
{
    if (downloadReply) {
        downloadReply->abort();
    }
}
