#include "app/services/upgrademanager.h"
#include "core/domain/literals.h"
#include "core/update/update_install.h"
#include "core/update/update_manifest.h"
#include "core/log/log_bus.h"
#include "version.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/isupportservice.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QUrl>
#include <QProcess>
#include <QIODevice>

UpgradeManager::UpgradeManager(net::NetworkExecutor *executor, ISupportService *support,
                             core::LogBus *log, QObject *parent)
    : QObject(parent), m_executor(executor), m_support(support), m_log(log)
{
    updatePd = nullptr;
}

void UpgradeManager::postLog(const QString &message) const
{
    if (m_log) {
        m_log->post(message);
    }
}

UpgradeManager::~UpgradeManager()
{
    upgradeFinished();
}

QString UpgradeManager::fileNameFromUrl(const QString &url)
{
    QString fileName;

    if (!url.isEmpty()) {
        int idx = static_cast<int>(url.lastIndexOf('/'));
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
    fsf.main = static_cast<int>(calcuSize);
    fsf.decimal = static_cast<int>(((size & 1023) * 10) >> 10);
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
    {
        return;
    }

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
        int v = static_cast<int>(bytesReceived * 100 / bytesTotal);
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

void UpgradeManager::downloadFinished(const QUrl &url, const QString &filePath)
{
    // 更新包由传输层直接落盘：这里拿到的是路径，不再是整包内容。
    if (filePath.isEmpty() || !QFile::exists(filePath)) {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("更新包内容为空，已取消安装。"));
        return;
    }

    // 清单与包在这里一起判：地址必须在名单内、传输必须受控、摘要必须存在。
    // 清单走的是未加密的通道，缺摘要就等于没校验——那种情况以前是"警告后放行"，
    // 现在一律拒绝安装。
    const core::update::ManifestVerdict verdict = core::update::checkUpdateManifest(
        url.url(), expectedSha256, allowedDownloadHosts(), insecureDownloadHosts());
    if (verdict != core::update::ManifestVerdict::Ok) {
        postLog(_("更新包被拒绝安装：%1（校验结论 %2）")
                    .arg(url.host(), verdictText(verdict)));
        QFile::remove(filePath);
        QMessageBox::warning(nullptr, tr("更新失败"),
                             tr("更新包未通过校验，已拒绝安装（%1）。").arg(verdictText(verdict)));
        return;
    }

    // 摘要对落盘文件流式计算：更新包上百 MB 时不必把整包读进内存，
    // 内存占用与包大小无关。
    if (!core::update::digestMatchesFile(expectedSha256, filePath)) {
        postLog(_("更新包 SHA-256 不匹配，已拒绝安装"));
        QFile::remove(filePath);
        QMessageBox::warning(nullptr, tr("更新失败"),
                             tr("更新包校验失败（SHA-256 不匹配），已拒绝安装。"));
        return;
    }

    doUpgrade(filePath);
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

QString UpgradeManager::installRoot() const
{
    // 每个版本一个子目录：旧版本留着，回滚时直接可用。
    // 算法只有一处（core::update::installRootFrom）：版本指针、待确认标记、
    // 更新落地都指着同一个根，两处各算一遍迟早算出两个不同的根。
    return core::update::installRootFrom(QCoreApplication::applicationDirPath());
}

void UpgradeManager::rollbackToPreviousVersion(const QString &previousDirName)
{
    // 悬着的更新标记必须一并清掉：它留着，下次启动还会再退一次。
    core::update::clearPendingUpdate(installRoot());
    if (previousDirName.isEmpty()) {
        return;
    }
    QString error;
    if (!core::update::writeVersionPointer(installRoot(), previousDirName, &error)) {
        postLog(_("回滚失败：无法写入版本指针：%1").arg(error));
        return;
    }
    postLog(_("已回退到上一版本：%1").arg(previousDirName));
}

void UpgradeManager::doUpgrade(const QString &fileName)
{
    // 进度对话框可能已经没了（用户取消过、或失败回调先到了）：
    // 没有它就不能继续——不能让一个空指针承担后面的流程。
    if (!updatePd) {
        QFile::remove(fileName);
        return;
    }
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
        QFile::remove(fileName);
        QMessageBox::warning(nullptr, tr("更新失败"), tr("缺少解压工具：%1").arg(sevenZip));
        return;
    }

    // 暂存目录放在安装根目录下，而不是系统临时目录：只有同卷时 rename 才是
    // 原子的。临时目录常常在另一个卷上，rename 失败后退化成逐文件拷贝，
    // 中途失败就会留下半截更新。
    const QString root = installRoot();
    const QString staging = QDir(root).filePath(_(".staging_") + newVersion);
    QDir(staging).removeRecursively();
    if (!QDir().mkpath(staging)) {
        upgradeFinished();
        QFile::remove(fileName);
        QMessageBox::warning(nullptr, tr("更新失败"), tr("无法创建暂存目录：%1").arg(staging));
        return;
    }
    int ret = QProcess::execute(sevenZip, {_("x"), _("-y"), _("-o") + staging, fileName});
    if (ret != 0) {
        upgradeFinished();
        QDir(staging).removeRecursively();
        QFile::remove(fileName);
        QMessageBox::warning(nullptr, tr("更新失败"), tr("%1: 解压文件失败").arg(fileName));
        return;
    }

    // 上一版本的目录名：更新失败时据此回滚。旧目录本身不删除。
    const QString previousDirName = core::update::readVersionPointer(root);
    const QString targetDir = QDir(root).filePath(_("yuny_") + newVersion);

    // 落地：优先同卷 rename（原子）；跨卷时退化成逐文件拷贝，且每一步都检查
    // 结果——拷贝失败必须报错，不能留下"看起来装好了"的半截安装。
    const core::update::InstallResult install =
        core::update::publishStagedDirectory(staging, targetDir);
    if (install.verdict != core::update::InstallVerdict::Ok) {
        upgradeFinished();
        QFile::remove(fileName);
        postLog(_("安装更新包失败：%1").arg(install.detail));
        QMessageBox::warning(nullptr, tr("更新失败"),
                             tr("安装更新包失败（%1），已保留当前版本。").arg(install.detail));
        return;
    }

    // 记录"当前应当运行的版本"：新版本起不来时据此回滚。
    QString pointerError;
    if (!core::update::writeVersionPointer(root, QDir(targetDir).dirName(), &pointerError)) {
        postLog(_("无法记录当前版本指针：%1").arg(pointerError));
    }

    // 从这里到新版本"确认可用"之间是悬着的：新版本可能起不来。
    // 把这段悬空期记在磁盘上——新版本走到可用时会清掉它；下次启动时它还在，
    // 就说明上一次更新没有走完，启动对账会按它退回旧版本。
    core::update::PendingUpdate pending;
    pending.targetDir = QDir(targetDir).dirName();
    pending.previousDir = previousDirName;
    QString pendingError;
    if (!core::update::writePendingUpdate(root, pending, &pendingError)) {
        postLog(_("无法记录待确认更新：%1").arg(pendingError));
    }

    upgradeFinished();
    // 下载包已经用完，删掉：它可能很大，留着只是占地方。
    QFile::remove(fileName);

#ifdef Q_OS_WIN
    const QString command = targetDir + _("/yuny.exe");
#else
    const QString command = targetDir + _("/yuny");
#endif
    if (!QFile::exists(command)) {
        rollbackToPreviousVersion(previousDirName);
        QMessageBox::warning(nullptr, tr("更新失败"), tr("%1: 文件不存在").arg(command));
        return;
    }

    ret = startProcess(command);
    if (ret != 0) {
        rollbackToPreviousVersion(previousDirName);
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
