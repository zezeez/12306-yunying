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
#include <QFutureWatcher>
#include <QWidget>
#include <QtConcurrent/QtConcurrentRun>

UpgradeManager::UpgradeManager(net::NetworkExecutor *executor, ISupportService *support,
                             core::LogBus *log, QObject *parent)
    : QObject(parent), m_executor(executor), m_support(support), m_log(log)
{
    m_workPool.setMaxThreadCount(2);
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
    // 评审 finding 3：旧实现在 GUI 线程自旋等待两个 watcher（各 3 秒）并对
    // 解压进程 waitForFinished(1000)，最长冻结界面约 7 秒；且"有界"只限定
    // 了等待动作，超时后任务仍在写安装目录，进程退出前 QThreadPool 析构照样
    // 等它，界面白卡一场。现在一律不在 GUI 线程等：
    //   * 取消令牌置位——排队中的校验/安装任务动手前自查，直接跳过；
    //   * 断开 watcher 回调——迟到结果不会打进正在析构的 this；
    //   * 解压进程 kill 后 deleteLater，不做阻塞式 waitForFinished。
    // 正在执行的线程池任务排到取消检查点即止；真正"主进程退出后继续落地"
    // 属于独立安装进程方案，超出本次小规模修复范围（见修复计划）。
    if (m_cancelToken) {
        m_cancelToken->store(true, std::memory_order_release);
    }
    // A3：宿主令牌先失效——安装任务的弱引用立刻解不到宿主，写入边界会止步。
    m_hostAlive.reset();
    if (m_installWatcher) {
        m_installWatcher->disconnect(this);
    }
    if (m_digestWatcher) {
        m_digestWatcher->disconnect(this);
    }
    if (m_extractProcess) {
        QProcess *process = m_extractProcess;
        m_extractProcess = nullptr;
        process->disconnect(this);
        if (process->state() != QProcess::NotRunning) {
            process->kill();
        }
        process->deleteLater();
    }
    // P3-4：退出前清掉本轮临时包与暂存目录。令牌已置位、watcher 已断开，
    // 排队任务不会再动手；已过检查点的任务若正占用文件，清理失败只记日志。
    discardArtifacts(m_pendingPackage, m_stagingDir);
    upgradeFinished();
}

bool UpgradeManager::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == updatePd && event->type() == QEvent::Close
        && m_state.state() == app::UpgradeState::Installing) {
        // 安装落地阶段禁止 X/Esc 隐藏进度框，避免"已经换了一半"却看不到进度。
        const auto reason = tr("正在安装更新，完成后将自动重启，暂不能关闭窗口");
        postLog(reason);
        return true;
    }
    return QObject::eventFilter(watched, event);
}

void UpgradeManager::resetCancelToken()
{
    m_cancelToken = std::make_shared<std::atomic<bool>>(false);
    // R2-P1-01：新一轮换轮次号。旧轮的异步回调按值捕获旧号，入口校验时失配
    // 即丢弃，不会作用到新一轮；与取消令牌一起构成"取消即作废"的完整语义。
    m_round.invalidate();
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
    // 新一轮开始：换一枚取消令牌。上一轮遗留的任务持有旧令牌，它们的取消
    // 与新流程互不干扰。
    resetCancelToken();

    if (!updatePd) {
        // P3-3：挂到主窗（UpgradeManager 的 QObject parent 就是主窗）。无父的
        // 进度框会变成顶层窗：主窗关掉它还在、安装中关它又会把流程打断。
        // QPointer 仍由 upgradeFinished() 在正常结束时释放；父窗先析构时它会
        // 自动置空，两条路径都不会留下悬空指针。
        QWidget *host = qobject_cast<QWidget *>(parent());
        updatePd = new QProgressDialog(tr("正在更新..."), tr("取消"), 0, 100, host);
        updatePd->setAutoClose(false);
        // P2-A2：标题栏 X 的 closeEvent 里会同步 emit canceled；若这里直连，
        // cancelUpgrade → upgradeFinished() 会在 closeEvent 返回前 delete 对话框，
        // 接着 Qt 还在已释放的 this 上访问 isModal()。改排队连接，让删除发生
        // 在事件循环的下一轮，closeEvent 已安全返回。
        connect(updatePd, &QProgressDialog::canceled, this, &UpgradeManager::cancelUpgrade,
                Qt::QueuedConnection);
        updatePd->installEventFilter(this);
    }
    downloadFileName = fileNameFromUrl(upgradeUrl);
    updatePd->setRange(0, 100);
    updatePd->setValue(0);
    updatePd->setLabelText(_("正在下载更新文件%1").arg(downloadFileName));
    updatePd->show();
    const QString url = upgradeUrl;
    // C2：把本轮轮次号传给下载，终态按轮次校验；取消后立即重开时旧轮结果无效。
    const quint64 roundId = m_round.value();
    m_executor->post([support = m_support, url, roundId]() {
        support->downloadFile(url, roundId);
    });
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
    // 置取消令牌：排队中尚未动手的校验/安装任务会自查跳过，不需要抢它的
    // future——工作线程只捕获令牌与参数，从不持有 this。
    if (m_cancelToken) {
        m_cancelToken->store(true, std::memory_order_release);
    }
    if (m_extractProcess && m_extractProcess->state() != QProcess::NotRunning) {
        m_extractProcess->kill();
    }
    m_executor->post([support = m_support]() { support->cancelDownload(); });
    postLog(_("用户取消了更新"));
    // P3-4：取消是终态，本轮临时包与暂存目录一并清掉；成员也清空，
    // 避免下一轮 prepareUpgrade 复用上一轮的残留路径。
    discardArtifacts(m_pendingPackage, m_stagingDir);
    m_pendingPackage.clear();
    m_stagingDir.clear();
    m_targetDir.clear();
    m_previousDirName.clear();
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
        updatePd->setLabelText(_("正在下载更新文件%1        已下载: %2.%3 %4/总共: %5.%6 %7  %8 %9/s")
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

void UpgradeManager::downloadFailed(const QUrl &url, quint64 roundId)
{
    // C2：轮次身份校验——取消后立即重开时，旧轮失败回包不得打断新一轮。
    if (!m_round.isCurrent(roundId)) {
        return;
    }
    // R2-P1-01：URL 身份校验——上一轮取消后，旧 URL 的失败回包可能排队到
    // 新一轮（新一轮可能用不同地址）。非本轮地址的失败不打断当前流程。
    if (!upgradeUrl.isEmpty() && url.url() != upgradeUrl) {
        postLog(_("忽略非本轮更新地址的失败回包：%1").arg(url.host()));
        return;
    }
    // 取消后网络层仍可能投递失败回调：它不是本轮的新结果，忽略。
    if (!m_state.fail()) {
        return;
    }
    upgradeFinished();
    QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"),
                         tr("更新文件下载失败，请前往 <a href=%1>%2</a> 手动下载更新文件.")
                             .arg(url.url(), url.url()));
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
    const auto cleanup = core::update::discardUpgradeArtifacts(filePath, m_stagingDir);
    if (!cleanup.ok) {
        postLog(_("更新残留清理失败：%1").arg(cleanup.detail));
    }
    m_stagingDir.clear();
    QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"), message);
}

void UpgradeManager::downloadFinished(const QUrl &url, const QString &filePath, quint64 roundId)
{
    // C2：轮次身份校验，取消后立即重开时旧轮下载完成不得进入新一轮。
    if (!m_round.isCurrent(roundId)) {
        return;
    }
    // 用户点了取消之后，下载完成信号可能已经在 GUI 事件队列里：
    // 它不是本轮的有效结果，绝不能继续解压安装。
    if (!m_state.beginVerifying()) {
        // P3-4：迟到的下载完成信号进不了流程，但包已经落盘——必须删掉。
        discardArtifacts(filePath, QString());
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
    // R2-P1-01：捕获发起时的轮次号。取消后再开新一轮时 m_round 已变，
    // 旧轮的迟到回调即使撞上新一轮的 Verifying 状态也会因轮次失配被丢弃。
    const quint64 digestRound = m_round.value();
    connect(watcher, &QFutureWatcher<bool>::finished, this,
            [this, watcher, filePath, digestRound]() {
                const bool ok = watcher->result();
                watcher->deleteLater();
                if (m_digestWatcher == watcher) {
                    m_digestWatcher = nullptr;
                }
                // 取消/失败/新一轮后迟到的校验结果：删包，不继续安装。
                // 轮次失配与状态检查都要判：状态可能被新一轮复用，轮次不会。
                if (!m_round.isCurrent(digestRound) || m_state.state() != app::UpgradeState::Verifying) {
                    discardArtifacts(filePath, QString());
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
    const auto digestToken = m_cancelToken;
    watcher->setFuture(QtConcurrent::run(&m_workPool, [expected, filePath, digestToken]() {
        // 取消/析构后排队的任务：不读磁盘、不算摘要，直接给失败结果。
        // 只有 bool 结果，失败与"摘要不符"在 finished 回调里走同一拒绝分支。
        if (digestToken->load(std::memory_order_acquire)) {
            return false;
        }
        return core::update::digestMatchesFile(expected, filePath);
    }));
}

int UpgradeManager::startProcess(const QString &file)
{
    // 评审 H3/M9：detached 启动策略已抽到 UpgradeLauncher（可独立测试），
    // 这里只保留 UI 副作用：启动失败提示，成功走正常退出路径。
    // 旧实现 new QProcess(this) 会在宿主退出时被析构并 kill 掉新版本。
    if (m_launcher.startDetached(file) == 0) {
        QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"),
                             tr("无法启动更新后的程序"));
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
        discardArtifacts(fileName, QString());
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

    // 上一次失败留下的暂存目录必须清干净才能解压：旧文件混进去就会装出
    // 新旧混杂的版本。清理失败是硬错误，不能带着残留继续。
    const auto stale = core::update::discardUpgradeArtifacts(QString(), staging);
    if (!stale.ok) {
        postLog(_("暂存目录清理失败：%1").arg(stale.detail));
        abortInstall(tr("暂存目录无法清除（%1）。").arg(stale.detail));
        return;
    }
    if (!QDir().mkpath(staging)) {
        abortInstall(tr("无法创建暂存目录：%1").arg(staging));
        return;
    }

    // 记住这一轮的落地上下文：解压是异步的，回调回来时参数已经不在栈上。
    m_pendingPackage = fileName;
    m_stagingDir = staging;
    m_targetDir = targetDir;
    // R2-P1-01：冻结本轮轮次，供异步 install watcher 回调校验身份。
    m_installRound.set(m_round.value());
    // 上一版本的目录名：更新失败时据此回滚。旧目录本身不删除。
    m_previousDirName = core::update::readVersionPointer(root);
    if (m_previousDirName.isEmpty()) {
        // T6：首次升级时指针从未种子化，回滚保护会静默失效并污染后续回滚目标。
        // 以当前运行目录（版本化兄弟布局）或安装根下现有版本目录补种指针。
        const QString appDir = QDir(QCoreApplication::applicationDirPath()).absolutePath();
        const QString rootAbs = QDir(root).absolutePath();
        if (appDir.compare(rootAbs, Qt::CaseInsensitive) != 0 &&
            appDir.startsWith(rootAbs + QLatin1Char('/'), Qt::CaseInsensitive)) {
            m_previousDirName = QDir(appDir).dirName();
        } else {
            QStringList existing = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
            existing.removeAll(QStringLiteral("staging"));
            if (!existing.isEmpty()) {
                m_previousDirName = existing.last();
            }
        }
        if (!m_previousDirName.isEmpty()) {
            QString seedError;
            if (!core::update::writeVersionPointer(root, m_previousDirName, &seedError)) {
                postLog(_("无法初始化版本指针：%1").arg(seedError));
            }
        }
    }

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

void UpgradeManager::discardArtifacts(const QString &packagePath, const QString &stagingDir)
{
    const auto cleanup = core::update::discardUpgradeArtifacts(packagePath, stagingDir);
    if (!cleanup.ok) {
        postLog(_("更新残留清理失败：%1").arg(cleanup.detail));
    }
}

void UpgradeManager::discardStaging()
{
    const auto cleanup = core::update::discardUpgradeArtifacts(QString(), m_stagingDir);
    if (!cleanup.ok) {
        postLog(_("暂存目录清理失败：%1").arg(cleanup.detail));
    }
    m_stagingDir.clear();
    m_targetDir.clear();
    m_previousDirName.clear();
}

void UpgradeManager::abortInstall(const QString &message)
{
    // 统一失败终态：落状态、清界面、删半成品与下载包、提示。
    m_state.fail();
    // 同时置取消令牌：失败后排队中的校验/安装任务也不再动手。
    if (m_cancelToken) {
        m_cancelToken->store(true, std::memory_order_release);
    }
    if (m_extractProcess) {
        QProcess *p = m_extractProcess;
        m_extractProcess = nullptr;
        p->disconnect(this);
        if (p->state() != QProcess::NotRunning) {
            p->kill();
        }
        // 不在 GUI 线程 waitForFinished：解压进程是 this 的子对象，
        // kill 后由事件循环 deleteLater 回收，界面不会被阻塞。
        p->deleteLater();
    }
    discardStaging();
    upgradeFinished();
    const auto cleanup = core::update::discardUpgradeArtifacts(m_pendingPackage, QString());
    if (!cleanup.ok) {
        postLog(_("更新残留清理失败：%1").arg(cleanup.detail));
    }
    m_pendingPackage.clear();
    postLog(message);
    QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"), message);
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
        // 取消/退出后杀进程也会触发 finished：它不是本轮有效结果，但包和
        // 暂存目录都必须清掉，不能让半成品留到下一次更新。
        discardStaging();
        discardArtifacts(package, QString());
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
        updatePd->setLabelText(_("正在安装更新，完成后将自动重启..."));
    }

    auto *watcher = new QFutureWatcher<core::update::InstallResult>(this);
    m_installWatcher = watcher;
    // R2-P1-01：捕获 doUpgrade 时冻结的轮次。旧轮 install 回调迟到时轮次失配，
    // 只清理本轮回调自带的包/暂存路径，绝不触发 completeInstall 写版本指针。
    const quint64 roundId = m_installRound.value();
    connect(watcher, &QFutureWatcher<core::update::InstallResult>::finished, this,
            [this, watcher, package, staging, targetDir, previousDirName, roundId]() {
                const core::update::InstallResult install = watcher->result();
                watcher->deleteLater();
                if (m_installWatcher == watcher) {
                    m_installWatcher = nullptr;
                }
                // 轮次失配或状态被置为非 Installing：清理暂存与下载包，
                // 不启动新版本、不污染新一轮的落地。
                if (!m_round.isCurrent(roundId) || m_state.state() != app::UpgradeState::Installing) {
                    discardArtifacts(package, staging);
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
    const auto installToken = m_cancelToken;
    const std::weak_ptr<std::atomic<bool>> hostAlive = m_hostAlive;
    watcher->setFuture(QtConcurrent::run(&m_workPool, [staging, targetDir, installToken, hostAlive]() {
        // 取消/析构后排队的任务：不碰安装目录。finished 回调会因状态已非
        // Installing 而走清理分支，不会把"取消"误报成安装失败弹窗。
        if (installToken->load(std::memory_order_acquire)) {
            core::update::InstallResult cancelled;
            cancelled.verdict = core::update::InstallVerdict::StagingMissing;
            cancelled.detail = QStringLiteral("install cancelled");
            cancelled.targetDir = targetDir;
            return cancelled;
        }
        // A3：宿主析构后 weak.lock() 失败；publishStagedDirectoryWithOps 会在
        // 每个破坏性写入边界再查一次，封堵"任务过了起点、管理器已析构"的窗口。
        const auto shouldAbort = [hostAlive]() {
            return core::update::hostAliveShouldAbort(hostAlive);
        };
        return core::update::publishStagedDirectoryWithOps(staging, targetDir,
                                                           core::update::realInstallFsOps(),
                                                           shouldAbort);
    }));
}

void UpgradeManager::completeInstall(const QString &package, const QString &targetDir,
                                     const QString &previousDirName)
{
    const QString root = installRoot();

    // R2-P1-02：先写"待确认标记"成功，再写版本指针。顺序反了会在两步之间
    // 留下"指针已指向新版本、却没有回滚标记"的窗口：新版本起不来时无从回滚。
    // 从这里到新版本"确认可用"之间是悬着的：新版本走到可用时清掉标记；下次
    // 启动时标记还在，就说明上次没走完，启动对账按它退回旧版本。
    core::update::PendingUpdate pending;
    pending.targetDir = QDir(targetDir).dirName();
    pending.previousDir = previousDirName;
    QString pendingError;
    if (!core::update::writePendingUpdate(root, pending, &pendingError)) {
        // fail-closed：标记写不出来就没有回滚保护，绝不启动新版本。
        postLog(_("无法记录待确认更新，已中止启动：%1").arg(pendingError));
        m_state.fail();
        discardArtifacts(package, QString());
        upgradeFinished();
        QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"),
                             tr("无法记录回滚标记，已保留当前版本，更新未完成。"));
        return;
    }

    // 记录"当前应当运行的版本"：新版本起不来时据此回滚。
    QString pointerError;
    if (!core::update::writeVersionPointer(root, QDir(targetDir).dirName(), &pointerError)) {
        // 指针写不出来：pending 已落盘但指针仍指向旧版本。清掉 pending 保持
        // 一致（否则启动对账会把一个从未真正切换的版本当失败回滚），中止启动。
        postLog(_("无法记录当前版本指针，已中止启动：%1").arg(pointerError));
        core::update::clearPendingUpdate(root);
        m_state.fail();
        discardArtifacts(package, QString());
        upgradeFinished();
        QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"),
                             tr("无法记录当前版本，已保留当前版本，更新未完成。"));
        return;
    }

    m_state.finish();
    upgradeFinished();
    m_pendingPackage.clear();
    m_stagingDir.clear();
    m_targetDir.clear();
    m_previousDirName.clear();
    // 下载包已经用完，删掉：它可能很大，留着只是占地方。
    const auto cleanup = core::update::discardUpgradeArtifacts(package, QString());
    if (!cleanup.ok) {
        postLog(_("下载包清理失败：%1").arg(cleanup.detail));
    }

#ifdef Q_OS_WIN
    const QString command = targetDir + _("/yuny.exe");
#else
    const QString command = targetDir + _("/yuny");
#endif
    if (!core::update::isPathInsideInstallRoot(root, command)) {
        rollbackToPreviousVersion(previousDirName);
        QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"),
                             tr("更新后的程序路径不合法，已回滚。"));
        return;
    }
    if (!QFile::exists(command)) {
        rollbackToPreviousVersion(previousDirName);
        QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"),
                             tr("%1: 文件不存在").arg(command));
        return;
    }

    if (startProcess(command) != 0) {
        rollbackToPreviousVersion(previousDirName);
        QMessageBox::warning(qobject_cast<QWidget *>(parent()), tr("更新失败"),
                             tr("无法启动更新后的进程"));
    }
}

void UpgradeManager::upgradeFinished()
{
    if (updatePd) {
        // QPointer 在 delete 后自动置空；显式清零保留原语义（父对象析构也会回收）。
        delete updatePd.data();
        updatePd.clear();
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
