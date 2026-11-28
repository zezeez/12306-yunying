#include "net/nethelper.h"
#include "core/domain/literals.h"
#include "12306.h"
#include "version.h"

#include <QDateTime>
#include <QNetworkReply>
#include <QUrl>


void NetHelper::checkUpdate()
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
    anyGet(url, &NetHelper::checkUpdateReply);
}

void NetHelper::checkUpdateReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        emit logMessage(_("检查更新失败"));
        return;
    }
    //qDebug() << varMap;
    emit updateInfoReceived(varMap);
}

void NetHelper::downloadFile(const QString &fileUrl)
{
    QUrl url(fileUrl);
    downloadReply = anyGet(url, &NetHelper::downloadFileReply);
    if (downloadReply) {
        connect(downloadReply, &QNetworkReply::downloadProgress,
                this, &NetHelper::downloadProgress);
        emit downloadProgressInitialized(0, QDateTime::currentSecsSinceEpoch());
    }
}

void NetHelper::downloadFileReply(QNetworkReply *reply)
{
    if (checkReplyOk(reply)) {
        emit downloadFailed(reply->url());
        return;
    }

    emit downloadFinished(reply->url(), reply->readAll());
}

void NetHelper::downloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    emit downloadProgressUpdated(bytesReceived, bytesTotal);
}

void NetHelper::cancelDownload()
{
    if (downloadReply) {
        downloadReply->abort();
    }
}
