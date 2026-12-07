#include "core/update/update_install.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

namespace core::update {

namespace {

// 目标目录腾挪时用的备份后缀。
const char kBackupSuffix[] = ".old";

// 待确认标记的落盘格式前缀。带版本号：格式将来要改时，旧版本读不懂就
// 当作"没有标记"，不会解析出半个含义。
const char kPendingPrefix[] = "v1:";

} // namespace

QString installRootFrom(const QString &applicationDirPath)
{
    // 程序跑在自己的版本目录里（yuny_1.0/yuny.exe），版本目录的上一级
    // 才是所有版本共用的根。
    return QDir::cleanPath(QDir(applicationDirPath).absolutePath() + QStringLiteral("/.."));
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
    const QString root = QFileInfo(installRoot).canonicalFilePath();
    const QString path = canonicalizeCandidate(candidate);
    return isStrictlyBelow(root, path);
}

bool copyDirectoryChecked(const QString &from, const QString &to, QString *failedFile)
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
            if (!copyDirectoryChecked(entry.absoluteFilePath(), dst, failedFile)) {
                return false;
            }
            continue;
        }
        // 关键：拷贝结果必须检查。旧实现忽略它，失败后照样启动半截安装。
        if (!QFile::copy(entry.absoluteFilePath(), dst)) {
            if (failedFile) {
                *failedFile = entry.absoluteFilePath();
            }
            return false;
        }
    }
    return true;
}

InstallResult publishStagedDirectory(const QString &stagingDir, const QString &targetDir)
{
    InstallResult result;
    result.targetDir = targetDir;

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
    if (hadTarget) {
        QDir(backup).removeRecursively();
        if (!QDir().rename(targetDir, backup)) {
            result.verdict = InstallVerdict::RenameFailed;
            result.detail = targetDir;
            return result;
        }
    }

    // 同卷 rename 是原子的：要么整个目录换过去，要么什么都没变。
    if (QDir().rename(stagingDir, targetDir)) {
        if (hadTarget) {
            QDir(backup).removeRecursively();
        }
        return result;
    }

    // 跨卷：退化成逐文件拷贝，每一步都检查结果。
    QString failed;
    if (!copyDirectoryChecked(stagingDir, targetDir, &failed)) {
        // 拷贝到一半的目录不能留下——它看起来"装好了"，实际是半截的。
        QDir(targetDir).removeRecursively();
        if (hadTarget) {
            // 旧目录必须恢复回去：更新失败不该把能用的旧版本也弄没了。
            QDir().rename(backup, targetDir);
        }
        result.verdict = InstallVerdict::CopyFailed;
        result.detail = failed;
        return result;
    }

    QDir(stagingDir).removeRecursively();
    if (hadTarget) {
        QDir(backup).removeRecursively();
    }
    return result;
}

QString versionPointerPath(const QString &installRoot)
{
    return QDir::cleanPath(installRoot) + QLatin1String("/.yunying_current");
}

bool writeVersionPointer(const QString &installRoot, const QString &dirName, QString *error)
{
    QFile file(versionPointerPath(installRoot));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    const QByteArray payload = dirName.toUtf8() + '\n';
    if (file.write(payload) != payload.size()) {
        if (error) {
            *error = file.errorString();
        }
        file.close();
        return false;
    }
    file.close();
    return true;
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
    QFile file(pendingUpdatePath(installRoot));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    const QByteArray payload = QByteArray(kPendingPrefix) + pending.targetDir.toUtf8() + '\n' +
                               pending.previousDir.toUtf8() + '\n';
    if (file.write(payload) != payload.size()) {
        if (error) {
            *error = file.errorString();
        }
        file.close();
        return false;
    }
    file.close();
    return true;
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
