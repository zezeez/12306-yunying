#include "net/supportclient.h"
#include "net/nethelper.h"
#include "core/domain/literals.h"
#include "12306.h"
#include "version.h"

#include <QDateTime>
#include <QNetworkReply>
#include <QUrl>
#include "net/httptransport.h"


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
    owner.http().anyGet(url, [this](QNetworkReply *reply_) { checkUpdateReply(reply_); });
}

void SupportClient::checkUpdateReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        owner.logMessage(_("检查更新失败"));
        return;
    }
    //qDebug() << varMap;
    emit updateInfoReceived(varMap);
}

void SupportClient::downloadFile(const QString &fileUrl)
{
    QUrl url(fileUrl);
    downloadReply = owner.http().anyGet(url, [this](QNetworkReply *reply_) { downloadFileReply(reply_); });
    if (downloadReply) {
        connect(downloadReply, &QNetworkReply::downloadProgress,
                this, &SupportClient::downloadProgress);
        emit downloadProgressInitialized(0, QDateTime::currentSecsSinceEpoch());
    }
}

void SupportClient::downloadFileReply(QNetworkReply *reply)
{
    if (owner.http().checkReplyOk(reply)) {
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
