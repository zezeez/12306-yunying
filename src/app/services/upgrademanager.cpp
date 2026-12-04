#include "app/services/upgrademanager.h"
#include "core/domain/literals.h"
#include "core/update/update_manifest.h"
#include "version.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/isupportservice.h"
#include "net/contracts/isupportservice.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QUrl>
#include <QProcess>
#include <QIODevice>

UpgradeManager::UpgradeManager(net::NetworkExecutor *executor, ISupportService *support, QObject *parent) : QObject(parent), m_executor(executor), m_support(support)
{
    updatePd = nullptr;
}

UpgradeManager::~UpgradeManager()
{
    upgradeFinished();
}

QString UpgradeManager::fileNameFromUrl(const QString &url)
{
    QString fileName;

    if (!url.isEmpty()) {
        int idx = url.lastIndexOf('/');
        if (idx != -1 && idx != url.size() - 1) {
             fileName = url.sliced(idx + 1);
        }
        if (fileName.isEmpty()) {
             fileName = _("yuny.zip");
        }
    } else {
        fileName = _("yuny.zip");
    }
    return fileName;
}

struct FileSizeFmt UpgradeManager::fileSizeToHumanNice(qint64 size)
{
    QStringList sizeUnit = {
        "B",
        "KB",
        "MB",
        "GB",
        "TB",
        "PB",
        "EB"
    };

    int sizeIdx = 0;
    quint64 calcuSize = size;
    while ((calcuSize >> 10) > 0) {
        calcuSize >>= 10;
        sizeIdx++;
    }
    struct FileSizeFmt fsf;
    fsf.main = calcuSize;
    fsf.decimal = ((size & 1023) * 10) >> 10;
    fsf.sizeUnit = sizeIdx < sizeUnit.size() ? sizeUnit[sizeIdx] : sizeUnit[sizeUnit.size() - 1];
    return fsf;
}

void UpgradeManager::setNewVersion(const QString &newVer)
{
    newVersion = newVer;
}

void UpgradeManager::setUpgradeUrl(const QString &url)
{
    upgradeUrl = url;
}

void UpgradeManager::setExpectedSha256(const QString &hash)
{
    expectedSha256 = hash.trimmed();
}

void UpgradeManager::prepareUpgrade()
{
    if (upgradeUrl.isEmpty() || newVersion.isEmpty())
        return;

    if (!updatePd) {
        updatePd = new QProgressDialog(tr("正在更新..."), tr("取消"), 0, 105);
        connect(updatePd, &QProgressDialog::canceled, this, &UpgradeManager::cancelUpgrade);
        downloadFileName = fileNameFromUrl(upgradeUrl);
        updatePd->setLabelText(_("正在下载更新文件%1").arg(downloadFileName));
        const QString url = upgradeUrl;
        m_executor->post([support = m_support, url]() { support->downloadFile(url); });
    }
}

void UpgradeManager::cancelUpgrade()
{
    m_executor->post([support = m_support]() { support->cancelDownload(); });
}

void UpgradeManager::downloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    // 取消/失败之后仍可能收到排队的进度信号：对话框已经删掉了，不能再解引用。
    if (!updatePd) {
        return;
    }
    qint64 currentSecs = QDateTime::currentSecsSinceEpoch();
    qint64 secs = currentSecs - lastDownloadTime;
    qint64 recvBytesInSecs = bytesReceived - lastBytesReceived;
    struct FileSizeFmt rInSecs;

    if (secs > 0) {
        rInSecs = fileSizeToHumanNice(recvBytesInSecs / secs);
        lastSizeInSec = rInSecs;
        lastDownloadTime = currentSecs;
        lastBytesReceived = bytesReceived;
    } else {
        rInSecs = lastSizeInSec;
    }

    struct FileSizeFmt r = fileSizeToHumanNice(bytesReceived);

    if (bytesTotal > 0) {
        int v = bytesReceived * 100 / bytesTotal;
        updatePd->setValue(v);
        struct FileSizeFmt t = fileSizeToHumanNice(bytesTotal);
        updatePd->setLabelText(_("正在下载更新文件%1        已下载: %2.%3 %4/总共: %5.%6 %7  %8 %10/s")
                                   .arg(downloadFileName)
                                   .arg(r.main)
                                   .arg(r.decimal)
                                   .arg(r.sizeUnit)
                                   .arg(t.main)
                                   .arg(t.decimal)
                                   .arg(t.sizeUnit)
                                   .arg(rInSecs.main)
                                   .arg(rInSecs.sizeUnit));
    } else {
        updatePd->setValue(0);
        updatePd->setLabelText(_("正在下载更新文件%1        已下载: %2.%3 %4/总共: 未知  %5 %6/s")
                                   .arg(downloadFileName)
                                   .arg(r.main)
                                   .arg(r.decimal)
                                   .arg(r.sizeUnit)
                                   .arg(rInSecs.main)
                                   .arg(rInSecs.sizeUnit));
    }
}

void UpgradeManager::downloadFailed(const QUrl &url)
{
    upgradeFinished();
    QMessageBox::warning(nullptr, tr("更新失败"), tr("更新文件下载失败，请前往 <a href=%1>%2</a> 手动下载更新文件.").arg(url.url(), url.url()));
}

QStringList UpgradeManager::allowedDownloadHosts() const
{
    return QString::fromLatin1(UPDATE_DOWNLOAD_HOSTS).split(QLatin1Char(','), Qt::SkipEmptyParts);
}

QStringList UpgradeManager::insecureDownloadHosts() const
{
    return QString::fromLatin1(UPDATE_INSECURE_HOSTS).split(QLatin1Char(','), Qt::SkipEmptyParts);
}

bool UpgradeManager::manifestAcceptable(const QString &downloadUrl, const QString &sha256) const
{
    return core::update::checkUpdateManifest(downloadUrl, sha256, allowedDownloadHosts(),
                                              insecureDownloadHosts())
        == core::update::ManifestVerdict::Ok;
}

namespace {

// 判定结果的中文措辞属于界面层：core 只给结论。
QString verdictText(core::update::ManifestVerdict verdict)
{
    switch (verdict) {
    case core::update::ManifestVerdict::Ok:
        return UpgradeManager::tr("校验通过");
    case core::update::ManifestVerdict::EmptyUrl:
        return UpgradeManager::tr("更新清单没有下载地址");
    case core::update::ManifestVerdict::MalformedUrl:
        return UpgradeManager::tr("更新地址不合法");
    case core::update::ManifestVerdict::UntrustedHost:
        return UpgradeManager::tr("更新地址的主机不在允许名单内");
    case core::update::ManifestVerdict::InsecureTransport:
        return UpgradeManager::tr("更新地址没有使用加密传输");
    case core::update::ManifestVerdict::MissingDigest:
        return UpgradeManager::tr("更新清单没有提供校验值");
    case core::update::ManifestVerdict::MalformedDigest:
        return UpgradeManager::tr("更新清单的校验值格式不合法");
    }
    return UpgradeManager::tr("未知原因");
}

} // namespace

void UpgradeManager::downloadFinished(const QUrl &url, const QByteArray &fileContent)
{
    if (fileContent.isEmpty()) {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("更新包内容为空，已取消安装。"));
        return;
    }

    // 清单与包在这里一起判：地址必须在名单内、传输必须受控、摘要必须存在。
    // 清单走的是未加密的通道，缺摘要就等于没校验——那种情况以前是"警告后放行"，
    // 现在一律拒绝安装。
    const core::update::ManifestVerdict verdict = core::update::checkUpdateManifest(
        url.url(), expectedSha256, allowedDownloadHosts(), insecureDownloadHosts());
    if (verdict != core::update::ManifestVerdict::Ok) {
        qWarning() << "refuse update package:" << url.url()
                   << "verdict" << static_cast<int>(verdict);
        QMessageBox::warning(nullptr, tr("更新失败"),
                             tr("更新包未通过校验，已拒绝安装（%1）。").arg(verdictText(verdict)));
        return;
    }
    if (!core::update::digestMatches(expectedSha256, fileContent)) {
        qWarning() << "update package sha256 mismatch, expected" << expectedSha256;
        QMessageBox::warning(nullptr, tr("更新失败"),
                             tr("更新包校验失败（SHA-256 不匹配），已拒绝安装。"));
        return;
    }

    // 先落到系统临时目录：校验通过才动安装目录。
    QDir tmp(QDir::tempPath() + _("/yuny_update"));
    if (!tmp.exists() && !tmp.mkpath(_("."))) {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("无法创建临时目录：%1").arg(tmp.path()));
        return;
    }
    const QString fileName = tmp.filePath(fileNameFromUrl(url.url()));
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("%1: 无法打开文件写入").arg(fileName));
        return;
    }
    if (file.write(fileContent) != fileContent.size()) {
        file.close();
        QFile::remove(fileName);
        QMessageBox::warning(nullptr, tr("更新失败"), tr("%1: 更新包写入不完整").arg(fileName));
        return;
    }
    file.close();
    doUpgrade(fileName);
}

int UpgradeManager::startProcess(const QString &file)
{
    QProcess *p = new QProcess;
    connect(p, &QProcess::started, this, []() {
        // 走正常退出路径（main 里会保存配置、关停网络线程），
        // 直接用 exit(0) 会跳过所有清理。
        QCoreApplication::exit(0);
    });
    connect(p, &QProcess::errorOccurred, this, [p](QProcess::ProcessError error) {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("无法启动目标进程: %1").arg(error));
        p->deleteLater();
    });
    p->start(file);
    //p->waitForStarted();

    return 0;
}

void UpgradeManager::copyDirRecursively(const QString &from, const QString &to)
{
    QDir src(from);
    if (!QDir().mkpath(to)) {
        return;
    }
    const QFileInfoList entries = src.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        const QString dst = to + QLatin1Char('/') + entry.fileName();
        if (entry.isDir()) {
            copyDirRecursively(entry.absoluteFilePath(), dst);
        } else {
            QFile::copy(entry.absoluteFilePath(), dst);
        }
    }
}

void UpgradeManager::doUpgrade(const QString &fileName)
{
    updatePd->setLabelText(_("正在解压文件%1").arg(fileName));
    // 7za 由发布包随程序一起分发，按可执行文件所在目录找，不依赖当前工作目录。
    const QDir appDir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    const QString sevenZip = appDir.filePath(_("7za.exe"));
#else
    const QString sevenZip = appDir.filePath(_("7za"));
#endif
    if (!QFile::exists(sevenZip)) {
        upgradeFinished();
        QMessageBox::warning(nullptr, tr("更新失败"), tr("缺少解压工具：%1").arg(sevenZip));
        return;
    }

    // 解压到临时暂存目录，全部成功后再替换安装目录，避免半截更新。
    QDir tmp(QDir::tempPath() + _("/yuny_update"));
    const QString staging = tmp.filePath(_("staged_") + newVersion);
    QDir(staging).removeRecursively();
    if (!QDir().mkpath(staging)) {
        upgradeFinished();
        QMessageBox::warning(nullptr, tr("更新失败"), tr("无法创建暂存目录：%1").arg(staging));
        return;
    }
    const QString installRoot = QDir::cleanPath(appDir.absolutePath() + _("/.."));
    int ret = QProcess::execute(sevenZip, {_("x"), _("-y"), _("-o") + staging, fileName});
    if (ret != 0) {
        upgradeFinished();
        QDir(staging).removeRecursively();
        QMessageBox::warning(nullptr, tr("更新失败"), tr("%1: 解压文件失败").arg(fileName));
        return;
    }

    const QString targetDir = installRoot + _("/yuny_") + newVersion;
    QDir(targetDir).removeRecursively();
    if (!QDir().rename(staging, targetDir)) {
        // 跨卷 rename 会失败：退化成逐文件拷贝。
        copyDirRecursively(staging, targetDir);
        QDir(staging).removeRecursively();
    }

    upgradeFinished();

#ifdef Q_OS_WIN
    const QString command = targetDir + _("/yuny.exe");
#else
    const QString command = targetDir + _("/yuny");
#endif
    if (!QFile::exists(command)) {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("%1: 文件不存在").arg(command));
        return;
    }

    ret = startProcess(command);
    if (ret == 0) {
        //exit(0);
    } else {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("无法启动更新后的进程"));
    }
}

void UpgradeManager::upgradeFinished()
{
    if (updatePd) {
        delete updatePd;
        updatePd = nullptr;
    }
}

void UpgradeManager::downloadProgressInit(qint64 receivedBytes, qint64 lastTime)
{
    lastBytesReceived = receivedBytes;
    lastDownloadTime = lastTime;
    lastSizeInSec.main = 0;
    lastSizeInSec.decimal = 0;
    lastSizeInSec.sizeUnit = _("B");
}

// 升级包下载的进度/失败/完成直接由升级管理器订阅，主窗口不再转发。
void UpgradeManager::wireServiceEvents()
{
    ISupportService *support = m_support;
    connect(support, &ISupportService::downloadProgressInitialized, this,
            &UpgradeManager::downloadProgressInit, Qt::QueuedConnection);
    connect(support, &ISupportService::downloadFailed, this,
            &UpgradeManager::downloadFailed, Qt::QueuedConnection);
    connect(support, &ISupportService::downloadFinished, this,
            &UpgradeManager::downloadFinished, Qt::QueuedConnection);
    connect(support, &ISupportService::downloadProgressUpdated, this,
            &UpgradeManager::downloadProgress, Qt::QueuedConnection);
}
