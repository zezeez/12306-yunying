#include "core/update/update_install.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QtGlobal>

namespace core::update {

namespace {

// 目标目录腾挪时用的备份后缀。
const char kBackupSuffix[] = ".old";

// 待确认标记的落盘格式前缀。带版本号：格式将来要改时，旧版本读不懂就
// 当作"没有标记"，不会解析出半个含义。
const char kPendingPrefix[] = "v1:";

// R2-P1-02：版本指针与待确认标记都是"回滚保护"的依据，绝不能写一半。
// QSaveFile 先写同目录临时文件再原子 rename；失败时 commit() 返回 false，
// 原文件保持不变。写失败必须让调用方中止升级，而不是只记日志后继续。
bool writeAtomic(const QString &path, const QByteArray &payload, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    if (file.write(payload) != payload.size()) {
        if (error) {
            *error = file.errorString();
        }
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

} // namespace

bool hostAliveShouldAbort(const std::weak_ptr<std::atomic<bool>> &hostAlive)
{
    const auto alive = hostAlive.lock();
    // 宿主已析构（weak 失效）或显式置 false → 中止；宿主存活（true）→ 继续安装。
    // 曾在此处误写为 alive->load()（存活时返回 true），导致安装必失败，故抽出单测锁语义。
    return !alive || !alive->load(std::memory_order_acquire);
}

// 真实文件系统操作。生产路径和注入用例的默认值都从这里取，
// 避免"测试走假实现、线上走另一套流程"的分叉。
// A3：调用方需要在写入边界附加取消检查，因此这是公开接口而非匿名实现。
InstallFsOps realInstallFsOps()
{
    InstallFsOps ops;
    ops.removeTree = [](const QString &path) { return QDir(path).removeRecursively(); };
    ops.renamePath = [](const QString &from, const QString &to) { return QDir().rename(from, to); };
    ops.copyFile = [](const QString &from, const QString &to) { return QFile::copy(from, to); };
    return ops;
}

namespace {

// copyDirectoryChecked 的可注入版本：拷贝失败必须能在测试里稳定复现。
bool copyDirectoryCheckedWithOps(const QString &from, const QString &to,
                                 QString *failedFile, const InstallFsOps &ops)
{
    QDir src(from);
    if (!src.exists()) {
        if (failedFile) {
            *failedFile = from;
        }
        return false;
    }
    if (!QDir().mkpath(to)) {
        if (failedFile) {
            *failedFile = to;
        }
        return false;
    }
    const QFileInfoList entries = src.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        const QString dst = to + QLatin1Char('/') + entry.fileName();
        if (entry.isDir()) {
            if (!copyDirectoryCheckedWithOps(entry.absoluteFilePath(), dst, failedFile, ops)) {
                return false;
            }
            continue;
        }
        // 关键：拷贝结果必须检查。旧实现忽略它，失败后照样启动半截安装。
        if (!ops.copyFile(entry.absoluteFilePath(), dst)) {
            if (failedFile) {
                *failedFile = entry.absoluteFilePath();
            }
            return false;
        }
    }
    return true;
}

} // namespace

QString installRootFrom(const QString &applicationDirPath,
                        InstallRootLayout layout,
                        const QString &userDataRoot)
{
    if (layout == InstallRootLayout::VersionedSibling) {
        // 程序跑在自己的版本目录里（yuny_1.0/yuny.exe），版本目录的上一级
        // 才是所有版本共用的根。Windows 发布布局保持旧行为，确保旧安装可升级。
        return QDir::cleanPath(QDir(applicationDirPath).absolutePath() + QStringLiteral("/.."));
    }

    QString base = userDataRoot;
    if (base.isEmpty()) {
        if (layout == InstallRootLayout::AppImageUserData) {
            // XDG_DATA_HOME 优先；QStandardPaths 在 Linux 上就是读它。
            base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        } else {
            base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        }
    }
    if (base.isEmpty()) {
        // 标准路径也取不到时给一个确定性兜底，不退回只读的程序目录。
        base = QDir::homePath() + QStringLiteral("/.local/share");
    }
    return QDir::cleanPath(base + QStringLiteral("/yuny/updates"));
}

QString installRootFrom(const QString &applicationDirPath)
{
#if defined(Q_OS_LINUX)
    // AppImage 挂载在 /tmp/.mount_*，只读；APPIMAGE 是官方运行时注入的环境变量。
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        return installRootFrom(applicationDirPath, InstallRootLayout::AppImageUserData);
    }
    return installRootFrom(applicationDirPath, InstallRootLayout::VersionedSibling);
#elif defined(Q_OS_MACOS)
    // 只有真正跑在签名 .app 包里才避开包内写入；命令行/测试二进制仍用旧布局。
    if (QDir::cleanPath(applicationDirPath).contains(QStringLiteral(".app/Contents/MacOS"))) {
        return installRootFrom(applicationDirPath, InstallRootLayout::MacAppSupport);
    }
    return installRootFrom(applicationDirPath, InstallRootLayout::VersionedSibling);
#else
    return installRootFrom(applicationDirPath, InstallRootLayout::VersionedSibling);
#endif
}

namespace {

bool isStrictlyBelow(const QString &root, const QString &path)
{
    if (root.isEmpty() || path.isEmpty() || path == root) {
        return false;
    }
    // 末尾补分隔符也顺带挡住 /opt/app2 冒充 /opt/app 的子路径。
    const QString prefix = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
#ifdef Q_OS_WIN
    return path.startsWith(prefix, Qt::CaseInsensitive);
#else
    return path.startsWith(prefix);
#endif
}

// 目录还不存在时 canonicalFilePath() 返回空串：先规范化已有的最近祖先，
// 再把剩余的目录名逐段挂回去。这样落地前的暂存目录/目标目录也能做检查。
QString canonicalizeCandidate(const QString &candidate)
{
    const QString direct = QFileInfo(candidate).canonicalFilePath();
    if (!direct.isEmpty()) {
        return direct;
    }

    QString absolute = QDir::cleanPath(candidate);
    if (!QDir::isAbsolutePath(absolute)) {
        return QString();
    }

    QStringList tail;
    QString parent = absolute;
    while (!parent.isEmpty()) {
        const QString canonicalParent = QFileInfo(parent).canonicalFilePath();
        if (!canonicalParent.isEmpty()) {
            QString result = canonicalParent;
            for (const QString &part : tail) {
                result = QDir(result).filePath(part);
            }
            return QDir::cleanPath(result);
        }
        const QFileInfo info(parent);
        const QString name = info.fileName();
        if (name.isEmpty()) {
            break;
        }
        tail.prepend(name);
        parent = info.absolutePath();
        if (parent == info.absoluteFilePath()) {
            break;
        }
    }
    return QString();
}

} // namespace

bool isPathInsideInstallRoot(const QString &installRoot, const QString &candidate)
{
    // H3：AppImage/macOS 的用户数据安装根在首次更新前并不存在，
    // QFileInfo(installRoot).canonicalFilePath() 会返回空串导致任何候选路径
    // 都被拒。根与候选统一走「最近存在祖先 + 剩余段」规范化。
    const QString root = canonicalizeCandidate(installRoot);
    const QString path = canonicalizeCandidate(candidate);
    return isStrictlyBelow(root, path);
}

bool copyDirectoryChecked(const QString &from, const QString &to, QString *failedFile)
{
    return copyDirectoryCheckedWithOps(from, to, failedFile, realInstallFsOps());
}

InstallResult publishStagedDirectory(const QString &stagingDir, const QString &targetDir)
{
    return publishStagedDirectoryWithOps(stagingDir, targetDir, realInstallFsOps());
}

InstallResult publishStagedDirectoryWithOps(const QString &stagingDir, const QString &targetDir,
                                            const InstallFsOps &ops,
                                            const std::function<bool()> &shouldAbort)
{
    InstallResult result;
    result.targetDir = targetDir;

    // A3：进入写入段前先看一眼宿主是否还活着；后续每个破坏性操作前再查一次。
    const auto aborted = [&shouldAbort]() { return shouldAbort && shouldAbort(); };
    const auto cancelled = [&result]() {
        result.verdict = InstallVerdict::StagingMissing;
        result.detail = QStringLiteral("install cancelled");
        return result;
    };
    if (aborted()) {
        return cancelled();
    }

    QDir staging(stagingDir);
    if (!staging.exists()) {
        result.verdict = InstallVerdict::StagingMissing;
        result.detail = stagingDir;
        return result;
    }

    // 目标目录已存在（同版本重装）：先移到备份位置，腾出目标名。
    // 后面无论成功还是失败，这个备份都能用来恢复。
    const QString backup = targetDir + QLatin1String(kBackupSuffix);
    const bool hadTarget = QDir(targetDir).exists();
    // 备份一旦建立，后续任何中止/失败都必须把旧版本挪回去；否则用户既没装上
    // 新版本，也失去了当前能用的旧版本。恢复失败单独上报 RestoreFailed。
    const auto restoreBackup = [&]() -> bool {
        if (!hadTarget || !QDir(backup).exists()) {
            return true;
        }
        if (ops.renamePath(backup, targetDir)) {
            return true;
        }
        result.verdict = InstallVerdict::RestoreFailed;
        result.detail = QStringList{backup, targetDir, QStringLiteral("install cancelled")}
                            .join(QLatin1Char('|'));
        return false;
    };
    if (hadTarget) {
        // P3-6：备份目录里残留的是上一次失败的半成品，移除失败就不能安全地
        // 把当前版本挪走——否则备份与半成品混在一起，恢复时无从判断哪个可用。
        if (aborted()) {
            return cancelled();
        }
        if (QDir(backup).exists() && !ops.removeTree(backup)) {
            result.verdict = InstallVerdict::CleanupFailed;
            result.detail = backup;
            return result;
        }
        if (aborted()) {
            return cancelled();
        }
        if (!ops.renamePath(targetDir, backup)) {
            result.verdict = InstallVerdict::RenameFailed;
            result.detail = targetDir;
            return result;
        }
    }

    // 同卷 rename 是原子的：要么整个目录换过去，要么什么都没变。
    if (aborted()) {
        if (!restoreBackup()) {
            return result;
        }
        return cancelled();
    }
    if (ops.renamePath(stagingDir, targetDir)) {
        // 新版本已经落地，这里失败不影响当前启动，但备份必须显式报出来，
        // 不能像旧实现那样静默留下一个可能被人误当成新版本的目录。
        if (hadTarget && QDir(backup).exists() && !ops.removeTree(backup)) {
            result.verdict = InstallVerdict::CleanupFailed;
            result.detail = backup;
        }
        return result;
    }

    // 跨卷：退化成逐文件拷贝，每一步都检查结果。
    if (aborted()) {
        if (!restoreBackup()) {
            return result;
        }
        return cancelled();
    }
    QString failed;
    if (!copyDirectoryCheckedWithOps(stagingDir, targetDir, &failed, ops)) {
        // 拷贝到一半的目录不能留下——它看起来"装好了"，实际是半截的。
        const bool partialRemoved =
            !QDir(targetDir).exists() || ops.removeTree(targetDir);
        bool restored = true;
        if (hadTarget) {
            // 旧目录必须恢复回去：更新失败不该把能用的旧版本也弄没了。
            restored = ops.renamePath(backup, targetDir);
        }
        if (hadTarget && !restored) {
            // 比 CopyFailed 更严重：旧版本也没了，必须单独上报。
            // core 只给事实，措辞留给 app：backup|target|原始失败项。
            result.verdict = InstallVerdict::RestoreFailed;
            result.detail = QStringList{backup, targetDir, failed}.join(QLatin1Char('|'));
        } else if (!partialRemoved) {
            result.verdict = InstallVerdict::CleanupFailed;
            result.detail = targetDir;
        } else {
            result.verdict = InstallVerdict::CopyFailed;
            result.detail = failed;
        }
        return result;
    }

    // 拷贝成功后的清理也检查返回值：暂存/备份残留会让下次更新误判目录状态。
    const bool stagingRemoved =
        !QDir(stagingDir).exists() || ops.removeTree(stagingDir);
    const bool backupRemoved =
        !hadTarget || !QDir(backup).exists() || ops.removeTree(backup);
    if (!stagingRemoved || !backupRemoved) {
        result.verdict = InstallVerdict::CleanupFailed;
        result.detail = !stagingRemoved ? stagingDir : backup;
    }
    return result;
}

CleanupResult discardUpgradeArtifacts(const QString &packagePath, const QString &stagingDir)
{
    CleanupResult result;
    if (!stagingDir.isEmpty() && QDir(stagingDir).exists()
        && !QDir(stagingDir).removeRecursively()) {
        result.ok = false;
        result.detail = stagingDir;
    }
    if (!packagePath.isEmpty() && QFile::exists(packagePath)
        && !QFile::remove(packagePath)) {
        result.ok = false;
        if (result.detail.isEmpty()) {
            result.detail = packagePath;
        }
    }
    return result;
}

QString versionPointerPath(const QString &installRoot)
{
    return QDir::cleanPath(installRoot) + QLatin1String("/.yunying_current");
}

bool writeVersionPointer(const QString &installRoot, const QString &dirName, QString *error)
{
    return writeAtomic(versionPointerPath(installRoot), dirName.toUtf8() + '\n', error);
}

QString readVersionPointer(const QString &installRoot)
{
    QFile file(versionPointerPath(installRoot));
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    const QString value = QString::fromUtf8(file.readAll()).trimmed();
    file.close();
    return value;
}

QString pendingUpdatePath(const QString &installRoot)
{
    return QDir::cleanPath(installRoot) + QLatin1String("/.yunying_pending");
}

bool writePendingUpdate(const QString &installRoot, const PendingUpdate &pending, QString *error)
{
    if (!pending.isValid()) {
        if (error) {
            *error = QStringLiteral("pending update has no target");
        }
        return false;
    }
    const QByteArray payload = QByteArray(kPendingPrefix) + pending.targetDir.toUtf8() + '\n' +
                               pending.previousDir.toUtf8() + '\n';
    return writeAtomic(pendingUpdatePath(installRoot), payload, error);
}

PendingUpdate readPendingUpdate(const QString &installRoot)
{
    PendingUpdate pending;
    QFile file(pendingUpdatePath(installRoot));
    if (!file.open(QIODevice::ReadOnly)) {
        return pending;
    }
    const QString text = QString::fromUtf8(file.readAll());
    file.close();

    const QStringList lines = text.split(QLatin1Char('\n'));
    if (lines.isEmpty()) {
        return pending;
    }
    const QString head = lines.first().trimmed();
    if (!head.startsWith(QLatin1String(kPendingPrefix))) {
        // 格式不认识：宁可当作"没有待确认的更新"，也不要解析出半个含义。
        return pending;
    }
    pending.targetDir = head.mid(int(sizeof(kPendingPrefix) - 1)).trimmed();
    if (lines.size() > 1) {
        pending.previousDir = lines.at(1).trimmed();
    }
    return pending;
}

bool clearPendingUpdate(const QString &installRoot)
{
    const QString path = pendingUpdatePath(installRoot);
    if (!QFile::exists(path)) {
        return true;
    }
    return QFile::remove(path);
}

} // namespace core::update
