#include "net/support/supportclient.h"
#include "net/transport/httptransport.h"
#include "core/domain/literals.h"
#include "core/update/update_install.h"
#include "net/common/endpoints.h"
#include "version.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QNetworkReply>
#include <QStandardPaths>
#include <QUrl>

using net::http::HttpRequest;

namespace {

// 平台由客户端自己决定，不从清单里读：它既是查询参数，也是签名覆盖的字段，
// 否则攻击者可以把别的平台的包签给当前用户。
QString currentPlatform()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("Windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("MACOS");
#else
    return QStringLiteral("Linux");
#endif
}

} // namespace


void SupportClient::checkUpdate()
{
    if (!requireNetworkThread("checkUpdate")) {
        return;
    }
    // 占位域名不可达：先关掉出站请求，不把不可用的检查抛给每个用户。
    // 服务端部署后把 version.h 的 UPDATE_CHECK_ENABLED 改成 1。
    if (!UPDATE_CHECK_ENABLED) {
        return;
    }

    QUrl url(_(CHECKUPDATEURL "?ver=%1&platform=%2")
                 .arg(THISVERSION, currentPlatform()));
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
    // 更新检查结果在 net 层解包成 core::UpdateInfo：界面不再自己判 status 分支、
    // 不再自己摸 verInfo 里的四个字段。
    emit updateInfoReceived(core::UpdateInfo::parse(varMap, currentPlatform()));
}

QString SupportClient::downloadDirectory()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
        .filePath(QStringLiteral("yuny_update"));
}

QString SupportClient::fileNameFromUrl(const QUrl &url)
{
    const QString path = url.path();
    const int idx = static_cast<int>(path.lastIndexOf(QLatin1Char('/')));
    QString name = (idx >= 0 && idx + 1 < path.size()) ? path.mid(idx + 1) : QString();
    if (name.isEmpty()) {
        name = QStringLiteral("yuny.zip");
    }
    // 文件名来自网络：只保留最后一段，且不许带路径分隔符，
    // 否则一个 "../.." 就能把下载写到别处去。
    name.replace(QLatin1Char('/'), QLatin1Char('_'));
    name.replace(QLatin1Char('\\'), QLatin1Char('_'));
    if (name == QLatin1String(".") || name == QLatin1String("..")) {
        name = QStringLiteral("yuny.zip");
    }
    return name;
}

void SupportClient::downloadFile(const QString &fileUrl)
{
    if (!requireNetworkThread("downloadFile")) {
        return;
    }
    QUrl url(fileUrl);
    m_downloadPath.clear();
    // R2-P1-08：新一轮的 reply 指针会替换 downloadReply，旧回包因身份不符被丢弃。

    const QString dir = downloadDirectory();
    if (!QDir().mkpath(dir)) {
        emit downloadFailed(url);
        return;
    }

    // 传输层直接流式落盘：整包不进内存，也不再跨线程传一次同样大小的字节。
    // 大小上限由传输层的落盘设备执行——超限即中止传输。
    net::http::HttpRequest request = HttpRequest::anonymousGet(url);
    request.downloadToPath = QDir(dir).filePath(fileNameFromUrl(url));
    request.downloadMaxBytes = core::update::kMaxUpdatePackageBytes;
    // 更新包可能有几十 MB：普通接口的 10s 空闲超时对慢链路过于激进，
    // 单独给它更宽的窗口；仍然是"无字节流动"超时，不是总时长上限。
    request.transferTimeoutMs = 60000;
    m_downloadPath = request.downloadToPath;

    downloadReply = http().send(request, [this](QNetworkReply *reply_) { downloadFileReply(reply_); });
    if (downloadReply) {
        connect(downloadReply, &QNetworkReply::downloadProgress,
                this, &SupportClient::downloadProgress);
        emit downloadProgressInitialized(0, QDateTime::currentSecsSinceEpoch());
    }
}

void SupportClient::downloadFileReply(QNetworkReply *reply)
{
    // R2-P1-08：只认当前这一轮的回包。取消后新 downloadFile 会把 downloadReply
    // 指向新 reply；旧轮回包到达时指针不匹配，直接忽略——它携带的 m_downloadPath
    // 语义已属于新轮，绝不能拿旧回包去删新文件、删新路径或误报新轮失败。
    if (reply != downloadReply.data()) {
        return;
    }
    // 落盘失败、写盘出错、超过大小上限：这几种情况 reply 的 error 都不是
    // NoError，checkReplyOk 会把它们判成失败。
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        // 半截文件没有用处：删掉，别让它留在磁盘上。
        if (!m_downloadPath.isEmpty()) {
            QFile::remove(m_downloadPath);
        }
        m_downloadPath.clear();
        emit downloadFailed(reply->url());
        return;
    }
    if (m_downloadPath.isEmpty() || !QFile::exists(m_downloadPath)) {
        emit downloadFailed(reply->url());
        return;
    }

    emit downloadFinished(reply->url(), m_downloadPath);
}

void SupportClient::downloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    emit downloadProgressUpdated(bytesReceived, bytesTotal);
}

void SupportClient::cancelDownload()
{
    if (!requireNetworkThread("cancelDownload")) {
        return;
    }
    if (downloadReply) {
        downloadReply->abort();
    }
}
