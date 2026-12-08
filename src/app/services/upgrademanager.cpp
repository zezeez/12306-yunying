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
#include <QElapsedTimer>
#include <QFile>
#include <QThread>
#include <QMessageBox>
#include <QUrl>
#include <QProcess>
#include <QIODevice>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

UpgradeManager::UpgradeManager(net::NetworkExecutor *executor, ISupportService *support,
                             core::LogBus *log, QObject *parent)
    : QObject(parent), m_executor(executor), m_support(support), m_log(log)
{
    // 解压进度只在对话框还活着时落到它上面；状态与对话框解耦后，
    // 迟到的进度信号不会解引用已删除的控件。
    connect(this, &UpgradeManager::installProgress, this, [this](int percent) {
        if (updatePd) {
            updatePd->setValue(percent);
        }
    });
}

void UpgradeManager::postLog(const QString &message) const
{
    if (m_log) {
        m_log->post(message);
    }
}

UpgradeManager::~UpgradeManager()
{
    // 线程池里的校验/安装可能还在跑：尽量等它结束再析构，避免工作线程还在
    // 读写安装目录时进程退出。但等待必须有界——Qt 6 的 waitForFinished() 无
    // 超时重载，任务卡死时会永久拖住退出（评审 H3）。这里先断开回调（避免
    // finished 打进正在析构的 this），再按 isFinished() 做最多 3 秒的有界等待。
    auto waitBounded = [](const QFutureWatcherBase *watcher) {
        if (watcher == nullptr) {
            return;
        }
        QElapsedTimer timer;
        timer.start();
        while (!watcher->isFinished() && timer.elapsed() < 3000) {
            QThread::msleep(10);
        }
    };
    if (m_installWatcher) {
        m_installWatcher->disconnect(this);
        waitBounded(m_installWatcher);
    }
    if (m_digestWatcher) {
        m_digestWatcher->disconnect(this);
        waitBounded(m_digestWatcher);
    }
    // 析构时解压可能还在跑：先杀掉，避免回调打到已经消失的 this。
    if (m_extractProcess) {
        // 先断开回调：waitForFinished 会处理事件，不能让 finished 打进正在析构的 this。
        m_extractProcess->disconnect(this);
        m_extractProcess->kill();
        m_extractProcess->waitForFinished(1000);
        delete m_extractProcess;
        m_extractProcess = nullptr;
    }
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
    // 最后一道入口校验：即使有人绕过 UpdateFlow 直接调这里，
    // 非法版本号也不会被记住，更不会进入后面的路径拼接。
    if (!core::update::isValidVersionString(newVer)) {
        postLog(_("拒绝更新：版本号 %1 不合法").arg(newVer));
        newVersion.clear();
        return;
    }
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
    if (upgradeUrl.isEmpty() || newVersion.isEmpty()) {
        return;
    }
    // 守卫是状态，不是对话框指针：失败/取消后状态停在终态，但允许从这里
    // 直接开始下一轮，用户不必重启程序。
    if (!m_state.beginDownload()) {
        postLog(_("更新正在进行中，忽略重复的确认请求"));
        return;
    }

    if (!updatePd) {
        updatePd = new QProgressDialog(tr("正在更新..."), tr("取消"), 0, 100);
        updatePd->setAutoClose(false);
        connect(updatePd, &QProgressDialog::canceled, this, &UpgradeManager::cancelUpgrade);
    }
    downloadFileName = fileNameFromUrl(upgradeUrl);
    updatePd->setRange(0, 100);
    updatePd->setValue(0);
    updatePd->setLabelText(_("正在下载更新文件%1").arg(downloadFileName));
    updatePd->show();
    const QString url = upgradeUrl;
    m_executor->post([support = m_support, url]() { support->downloadFile(url); });
}

void UpgradeManager::cancelUpgrade()
{
    // 安装落地已经在线程池里跑，目录可能正被原子替换/逐文件拷贝；
    // 此时取消会留下"已经换了一半"的状态。安装阶段禁用取消入口，
    // 这里再做一次防御，忽略迟到的取消请求。
    if (m_state.state() == app::UpgradeState::Installing) {
        postLog(_("正在安装更新，取消请求已忽略"));
        return;
    }
    // 取消是流程终态，不只是"中断下载"：后续排队的进度/完成回调一律失效。
    if (!m_state.cancel()) {
        return;
    }
    if (m_extractProcess) {
        m_extractProcess->kill();
    }
    m_executor->post([support = m_support]() { support->cancelDownload(); });
    postLog(_("用户取消了更新"));
    upgradeFinished();
}

void UpgradeManager::downloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    // 取消/失败之后仍可能收到排队的进度信号：状态已经不是 Downloading，
    // 此时对话框可能也删掉了，不能再解引用。
    if (m_state.state() != app::UpgradeState::Downloading || !updatePd) {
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
    // 取消后网络层仍可能投递失败回调：它不是本轮的新结果，忽略。
    if (!m_state.fail()) {
        return;
    }
    upgradeFinished();
    QMessageBox::warning(nullptr, tr("更新失败"), tr("更新文件下载失败，请前往 <a href=%1>%2</a> 手动下载更新文件.").arg(url.url(), url.url()));
}

bool UpgradeManager::manifestAcceptable(const QString &downloadUrl, const QString &sha256) const
{
    return core::update::checkUpdateManifest(downloadUrl, sha256)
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

void UpgradeManager::rejectPackage(const QString &filePath, const QString &message)
{
    m_state.fail();
    upgradeFinished();
    if (!filePath.isEmpty()) {
        QFile::remove(filePath);
    }
    QMessageBox::warning(nullptr, tr("更新失败"), message);
}

void UpgradeManager::downloadFinished(const QUrl &url, const QString &filePath)
{
    // 用户点了取消之后，下载完成信号可能已经在 GUI 事件队列里：
    // 它不是本轮的有效结果，绝不能继续解压安装。
    if (!m_state.beginVerifying()) {
        return;
    }

    // 更新包由传输层直接落盘：这里拿到的是路径，不再是整包内容。
    if (filePath.isEmpty() || !QFile::exists(filePath)) {
        rejectPackage(filePath, tr("更新包内容为空，已取消安装。"));
        return;
    }

    // 地址与摘要在 UpdateFlow 里已经随清单一起验过签名；这里再按当前地址
    // 判一次（防运行时被改过）：主机固定、必须 https、摘要必须存在。
    const core::update::ManifestVerdict verdict =
        core::update::checkUpdateManifest(url.url(), expectedSha256);
    if (verdict != core::update::ManifestVerdict::Ok) {
        postLog(_("更新包被拒绝安装：%1（校验结论 %2）")
                    .arg(url.host(), verdictText(verdict)));
        rejectPackage(filePath,
                      tr("更新包未通过校验，已拒绝安装（%1）。").arg(verdictText(verdict)));
        return;
    }

    // 摘要对落盘文件流式计算：更新包上百 MB 时不必把整包读进内存，
    // 内存占用与包大小无关。但计算本身是 CPU/磁盘重活，放到线程池，
    // GUI 线程只等结果，避免校验期间窗口无响应。
    const QString expected = expectedSha256;
    auto *watcher = new QFutureWatcher<bool>(this);
    m_digestWatcher = watcher;
    connect(watcher, &QFutureWatcher<bool>::finished, this,
            [this, watcher, filePath]() {
                const bool ok = watcher->result();
                watcher->deleteLater();
                if (m_digestWatcher == watcher) {
                    m_digestWatcher = nullptr;
                }
                // 取消/失败后迟到的校验结果：删包，不继续安装。
                if (m_state.state() != app::UpgradeState::Verifying) {
                    if (!filePath.isEmpty()) {
                        QFile::remove(filePath);
                    }
                    return;
                }
                if (!ok) {
                    postLog(_("更新包 SHA-256 不匹配，已拒绝安装"));
                    rejectPackage(filePath,
                                  tr("更新包校验失败（SHA-256 不匹配），已拒绝安装。"));
                    return;
                }
                doUpgrade(filePath);
            });
    watcher->setFuture(QtConcurrent::run([expected, filePath]() {
        return core::update::digestMatchesFile(expected, filePath);
    }));
}

int UpgradeManager::startProcess(const QString &file)
{
    // 评审 H3：旧实现 new QProcess(this)，started 后 exit(0)。进程退出时
    // MainWindow 析构会连带析构这个 QProcess，Qt 会 kill 它仍在运行的子进程
    // —— 刚启动的新版本被宿主退出一起杀掉，用户看到"更新没反应"。
    // startDetached 让新进程与宿主彻底解耦，且不保留任何 QProcess 实例，
    // 成功/失败路径都没有所有权问题。
    qint64 pid = 0;
    const bool started = QProcess::startDetached(file, QStringList(), QString(), &pid);
    if (!started || pid <= 0) {
        QMessageBox::warning(nullptr, tr("更新失败"), tr("无法启动更新后的程序"));
        return -1;
    }
    // 新进程已独立运行；走正常退出路径（main 里保存配置、关停网络线程），
    // 直接用 exit(0) 会跳过所有清理。
    QCoreApplication::exit(0);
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
    // 只有校验通过（Verifying → Installing）才能进来；取消后排队的完成回调
    // 会在状态转换处被拦下，不会走到解压。
    if (!m_state.beginInstalling()) {
        QFile::remove(fileName);
        return;
    }

    // 7za 由发布包随程序一起分发，按可执行文件所在目录找，不依赖当前工作目录。
    const QDir appDir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    const QString sevenZip = appDir.filePath(_("7za.exe"));
#else
    const QString sevenZip = appDir.filePath(_("7za"));
#endif
    if (!QFile::exists(sevenZip)) {
        abortInstall(tr("缺少解压工具：%1").arg(sevenZip));
        return;
    }

    // 暂存目录放在安装根目录下，而不是系统临时目录：只有同卷时 rename 才是
    // 原子的。临时目录常常在另一个卷上，rename 失败后退化成逐文件拷贝，
    // 中途失败就会留下半截更新。
    const QString root = installRoot();
    const QString staging = QDir(root).filePath(_(".staging_") + newVersion);

    // 校验必须发生在 removeRecursively / mkpath 之前：非法路径连删都不能删。
    // 版本号格式（第一道）与规范化后的物理路径（第二道）都过，才允许落地。
    const QString targetDir = QDir(root).filePath(_("yuny_") + newVersion);
    if (!core::update::isValidVersionString(newVersion)
        || !core::update::isPathInsideInstallRoot(root, staging)
        || !core::update::isPathInsideInstallRoot(root, targetDir)) {
        postLog(_("拒绝安装：%1").arg(newVersion));
        abortInstall(tr("更新路径不合法，已拒绝安装（%1）。").arg(newVersion));
        return;
    }

    QDir(staging).removeRecursively();
    if (!QDir().mkpath(staging)) {
        abortInstall(tr("无法创建暂存目录：%1").arg(staging));
        return;
    }

    // 记住这一轮的落地上下文：解压是异步的，回调回来时参数已经不在栈上。
    m_pendingPackage = fileName;
    m_stagingDir = staging;
    m_targetDir = targetDir;
    // 上一版本的目录名：更新失败时据此回滚。旧目录本身不删除。
    m_previousDirName = core::update::readVersionPointer(root);

    if (updatePd) {
        updatePd->setRange(0, 100);
        updatePd->setValue(0);
        updatePd->setLabelText(_("正在解压文件%1").arg(fileName));
    }

    m_extractProcess = new QProcess(this);
    m_extractProcess->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_extractProcess, &QProcess::readyReadStandardOutput, this, [this]() {
        const QByteArray output = m_extractProcess->readAllStandardOutput();
        // 7za 的进度行形如 " 45%"；取 0..100 的整数百分比，其它输出忽略。
        for (int i = 0; i < output.size(); ++i) {
            if (output[i] != '%') {
                continue;
            }
            int j = i - 1;
            while (j >= 0 && output[j] >= '0' && output[j] <= '9') {
                --j;
            }
            bool ok = false;
            const int percent = QByteArray::fromRawData(output.constData() + j + 1, i - j - 1)
                                    .toInt(&ok);
            if (ok && percent >= 0 && percent <= 100) {
                emit installProgress(percent);
            }
        }
    });
    connect(m_extractProcess, &QProcess::finished, this, &UpgradeManager::extractFinished);
    connect(m_extractProcess, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error) {
                if (m_state.state() == app::UpgradeState::Installing) {
                    abortInstall(tr("解压进程启动失败（%1）").arg(error));
                }
            });
    // QProcess::execute 会同步等解压结束：几十 MB 到上百 MB 期间 GUI 线程
    // 既不重绘也不能响应取消，Windows 还会标"未响应"。这里改成异步启动。
    m_extractProcess->start(sevenZip, {_("x"), _("-y"), _("-o") + staging, fileName});
}

void UpgradeManager::discardStaging()
{
    if (!m_stagingDir.isEmpty()) {
        QDir(m_stagingDir).removeRecursively();
    }
    m_stagingDir.clear();
    m_targetDir.clear();
    m_previousDirName.clear();
}

void UpgradeManager::abortInstall(const QString &message)
{
    // 统一失败终态：落状态、清界面、删半成品与下载包、提示。
    m_state.fail();
    if (m_extractProcess) {
        QProcess *p = m_extractProcess;
        m_extractProcess = nullptr;
        p->disconnect(this);
        p->kill();
        p->waitForFinished(1000);
        delete p;
    }
    discardStaging();
    upgradeFinished();
    if (!m_pendingPackage.isEmpty()) {
        QFile::remove(m_pendingPackage);
        m_pendingPackage.clear();
    }
    postLog(message);
    QMessageBox::warning(nullptr, tr("更新失败"), message);
}

void UpgradeManager::extractFinished(int exitCode, QProcess::ExitStatus status)
{
    if (m_extractProcess) {
        QProcess *p = m_extractProcess;
        m_extractProcess = nullptr;
        p->deleteLater();
    }

    const QString package = m_pendingPackage;
    const QString staging = m_stagingDir;
    const QString targetDir = m_targetDir;
    const QString previousDirName = m_previousDirName;

    // 取消后杀掉解压进程也会触发 finished：它不是本轮的有效结果。
    if (m_state.state() != app::UpgradeState::Installing) {
        discardStaging();
        if (!package.isEmpty()) {
            QFile::remove(package);
        }
        m_pendingPackage.clear();
        return;
    }
    if (status != QProcess::NormalExit || exitCode != 0) {
        abortInstall(tr("%1: 解压文件失败").arg(package));
        return;
    }
    emit installProgress(100);

    // 安装落地是重 I/O：跨卷时会退化成逐文件递归拷贝，全部放在线程池里，
    // GUI 只等"成功/失败"这个事实。安装阶段禁用取消，避免目录换到一半
    // 被中断；取消入口另有防御。
    if (updatePd) {
        updatePd->setCancelButton(nullptr);
        updatePd->setLabelText(_("正在安装更新..."));
    }

    auto *watcher = new QFutureWatcher<core::update::InstallResult>(this);
    m_installWatcher = watcher;
    connect(watcher, &QFutureWatcher<core::update::InstallResult>::finished, this,
            [this, watcher, package, staging, targetDir, previousDirName]() {
                const core::update::InstallResult install = watcher->result();
                watcher->deleteLater();
                if (m_installWatcher == watcher) {
                    m_installWatcher = nullptr;
                }
                // 理论上安装阶段已禁用取消；若仍被置为终态，清理暂存与下载包，
                // 不启动新版本。
                if (m_state.state() != app::UpgradeState::Installing) {
                    QDir(staging).removeRecursively();
                    if (!package.isEmpty()) {
                        QFile::remove(package);
                    }
                    return;
                }
                if (install.verdict != core::update::InstallVerdict::Ok) {
                    postLog(_("安装更新包失败：%1").arg(install.detail));
                    abortInstall(tr("安装更新包失败（%1），已保留当前版本。")
                                     .arg(install.detail));
                    return;
                }
                completeInstall(package, targetDir, previousDirName);
            });
    watcher->setFuture(QtConcurrent::run([staging, targetDir]() {
        return core::update::publishStagedDirectory(staging, targetDir);
    }));
}

void UpgradeManager::completeInstall(const QString &package, const QString &targetDir,
                                     const QString &previousDirName)
{
    const QString root = installRoot();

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

    m_state.finish();
    upgradeFinished();
    m_pendingPackage.clear();
    m_stagingDir.clear();
    m_targetDir.clear();
    m_previousDirName.clear();
    // 下载包已经用完，删掉：它可能很大，留着只是占地方。
    QFile::remove(package);

#ifdef Q_OS_WIN
    const QString command = targetDir + _("/yuny.exe");
#else
    const QString command = targetDir + _("/yuny");
#endif
    if (!core::update::isPathInsideInstallRoot(root, command)) {
        rollbackToPreviousVersion(previousDirName);
        QMessageBox::warning(nullptr, tr("更新失败"), tr("更新后的程序路径不合法，已回滚。"));
        return;
    }
    if (!QFile::exists(command)) {
        rollbackToPreviousVersion(previousDirName);
        QMessageBox::warning(nullptr, tr("更新失败"), tr("%1: 文件不存在").arg(command));
        return;
    }

    if (startProcess(command) != 0) {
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
