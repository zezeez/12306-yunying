#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <atomic>
#include <memory>

#include "core/update/update_install.h"

namespace {

// 与生产路径相同的默认文件系统操作；单个用例只替换自己要注入的那一步。
core::update::InstallFsOps defaultInstallFsOps()
{
    core::update::InstallFsOps ops;
    ops.removeTree = [](const QString &path) { return QDir(path).removeRecursively(); };
    ops.renamePath = [](const QString &from, const QString &to) { return QDir().rename(from, to); };
    ops.copyFile = [](const QString &from, const QString &to) { return QFile::copy(from, to); };
    return ops;
}

} // namespace

// 更新包怎么落到安装目录。
//
// 旧实现的两处硬伤（审查报告 Medium 第 9 条）：
//   * 解压到系统临时目录，而临时目录与安装目录常常不在同一个卷上，
//     rename 失败后退化成逐文件拷贝；
//   * 那个拷贝不检查 QFile::copy 的返回值——磁盘满、权限不足被静默吞掉，
//     目录看上去"装好了"，实际是半截的，然后照样去启动它。
//
// 这里守住：原子替换、拷贝失败必须报错、上一版本保留与回滚指针。
class UpdateInstallTest : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void publishMovesStagedDirectoryIntoPlace();
    void publishReplacesExistingTarget();
    void publishKeepsPreviousVersionDirectory();
    void publishFailsWhenStagingIsMissing();
    // A3：宿主存活令牌 → 是否中止的三态语义（F01 语义反转回归）。
    void hostAliveShouldAbortWhenHostAliveIsTrue();
    void hostAliveShouldAbortWhenTokenExplicitlyCleared();
    void hostAliveShouldAbortWhenHostDestroyed();
    // A3：宿主已析构时写入边界必须止步，安装目录不能被半成品覆盖。
    void publishAbortsAtWriteBoundaryWhenHostGone();
    // R2-P1-03：备份建立后中止，旧版本必须原样恢复。
    void publishAbortAfterBackupRestoresOldVersion();
    void publishReportsRestoreFailureWhenBackupCannotBeRestored();
    void publishReportsCleanupFailureWhenBackupResidueCannotBeRemoved();
    void publishReportsCleanupFailureWhenRenamedBackupCannotBeRemoved();
    void publishReportsCleanupFailureWhenStagingRemovalFails();
    void discardArtifactsRemovesPackageAndStaging();
    void discardArtifactsIsIdempotent();
    void copyDirectoryReportsFailingFile();
    void versionPointerRoundTrips();
    void versionPointerMissingReadsEmpty();
    void pendingUpdateRoundTrips();
    void pendingUpdateMissingReadsEmpty();
    void pendingUpdateCanBeCleared();
    void pendingUpdateRejectsUnknownFormat();
    void installRootIsParentOfVersionDir();
    void installRootLayoutsAvoidReadOnlyAppDirs();
    void pathContainmentRejectsEscape();
    void pathContainmentAllowsMissingInstallRoot();

private:
    // 在 dir 下建一个文件，返回它的绝对路径。
    static QString writeFile(const QString &dir, const QString &name, const QByteArray &content);

    QTemporaryDir m_dir;
    QString m_root;
    int m_caseIndex = 0;
};

QString UpdateInstallTest::writeFile(const QString &dir, const QString &name, const QByteArray &content)
{
    QString path = QDir(dir).filePath(name);
    // 父目录可能还没建（例如 "sub/data.txt"）。
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return QString();
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return QString();
    }
    file.write(content);
    file.close();
    return path;
}

void UpdateInstallTest::init()
{
    QVERIFY(m_dir.isValid());
    // 每个用例一个独立子目录：上一个用例留下的目录不能影响下一个。
    m_root = QDir(m_dir.path()).filePath(QStringLiteral("case%1").arg(m_caseIndex++));
    QVERIFY(QDir().mkpath(m_root));
}

// 暂存目录被整体搬到目标位置：内容一致，暂存目录随之消失。
void UpdateInstallTest::publishMovesStagedDirectoryIntoPlace()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("yuny.exe"), QByteArray("binary")).size() > 0);
    QVERIFY(writeFile(staging, QStringLiteral("sub/data.txt"), QByteArray("data")).size() > 0);

    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    const auto result = core::update::publishStagedDirectory(staging, target);

    QCOMPARE(result.verdict, core::update::InstallVerdict::Ok);
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("yuny.exe"))));
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("sub/data.txt"))));
    // 暂存目录已经搬走：留着就是一份没人认领的垃圾。
    QVERIFY(!QDir(staging).exists());
}

// 同版本重装：目标目录原来的内容必须被新内容替换，不能两份混在一起。
void UpdateInstallTest::publishReplacesExistingTarget()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);

    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    QVERIFY(writeFile(target, QStringLiteral("old.txt"), QByteArray("old")).size() > 0);

    const auto result = core::update::publishStagedDirectory(staging, target);
    QCOMPARE(result.verdict, core::update::InstallVerdict::Ok);
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("new.txt"))));
    QVERIFY(!QFile::exists(QDir(target).filePath(QStringLiteral("old.txt"))));
}

// 上一版本的目录必须原样保留：更新失败时它就是回滚目标。
void UpdateInstallTest::publishKeepsPreviousVersionDirectory()
{
    const QString previous = QDir(m_root).filePath(QStringLiteral("yuny_0.9"));
    QVERIFY(writeFile(previous, QStringLiteral("yuny.exe"), QByteArray("old")).size() > 0);

    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("yuny.exe"), QByteArray("new")).size() > 0);
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));

    const auto result = core::update::publishStagedDirectory(staging, target);
    QCOMPARE(result.verdict, core::update::InstallVerdict::Ok);
    // 旧版本目录没被动过。
    QVERIFY(QFile::exists(QDir(previous).filePath(QStringLiteral("yuny.exe"))));
}

// 暂存目录不存在（解压失败）时必须报错，不能装出一个空目录。
void UpdateInstallTest::publishFailsWhenStagingIsMissing()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("never-created"));
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));

    const auto result = core::update::publishStagedDirectory(staging, target);
    QCOMPARE(result.verdict, core::update::InstallVerdict::StagingMissing);
    // 解压失败不该留下一个空目录：它看起来像装好了，实际什么都没装。
    QVERIFY(!QDir(target).exists());
}

// F01：宿主存活（令牌为 true）时绝不中止——这是曾被写反的那一态。
// 写反会让 publishStagedDirectoryWithOps 在第一个写入边界就返回 StagingMissing，
// 宿主正常运行时更新 100% 失败。
void UpdateInstallTest::hostAliveShouldAbortWhenHostAliveIsTrue()
{
    auto token = std::make_shared<std::atomic<bool>>(true);
    std::weak_ptr<std::atomic<bool>> weak = token;
    QVERIFY(!core::update::hostAliveShouldAbort(weak));
    // 重复调用仍为继续，确认无状态残留。
    QVERIFY(!core::update::hostAliveShouldAbort(weak));
}

// 退出前主动置 false：即使 shared_ptr 还活着，也应判定为中止。
void UpdateInstallTest::hostAliveShouldAbortWhenTokenExplicitlyCleared()
{
    auto token = std::make_shared<std::atomic<bool>>(true);
    std::weak_ptr<std::atomic<bool>> weak = token;
    token->store(false, std::memory_order_release);
    QVERIFY(core::update::hostAliveShouldAbort(weak));
}

// 宿主析构（shared_ptr 释放）后 weak.lock() 失败：判定为中止。
void UpdateInstallTest::hostAliveShouldAbortWhenHostDestroyed()
{
    std::weak_ptr<std::atomic<bool>> weak;
    {
        auto token = std::make_shared<std::atomic<bool>>(true);
        weak = token;
        QVERIFY(!core::update::hostAliveShouldAbort(weak));
    }
    QVERIFY(weak.expired());
    QVERIFY(core::update::hostAliveShouldAbort(weak));
}

// 拷贝失败 + 旧版本也恢复不回去：必须报 RestoreFailed，不能降级成普通拷贝失败。
// 旧版本还在备份目录里，detail 要把备份/目标/原始失败项都带上，交给界面层翻译。
void UpdateInstallTest::publishReportsRestoreFailureWhenBackupCannotBeRestored()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    QVERIFY(writeFile(target, QStringLiteral("old.txt"), QByteArray("old")).size() > 0);
    const QString backup = target + QStringLiteral(".old");

    auto ops = defaultInstallFsOps();
    // 暂存→目标失败：逼入逐文件拷贝路径；备份→目标失败：回滚失败。
    ops.renamePath = [&staging, &backup, &target](const QString &from, const QString &to) {
        if ((from == staging && to == target) || (from == backup && to == target)) {
            return false;
        }
        return QDir().rename(from, to);
    };
    ops.copyFile = [](const QString &, const QString &) { return false; };

    const auto result = core::update::publishStagedDirectoryWithOps(staging, target, ops);
    QCOMPARE(result.verdict, core::update::InstallVerdict::RestoreFailed);
    QVERIFY(result.detail.contains(backup));
    QVERIFY(result.detail.contains(target));
    // 旧版本没被恢复但也没被丢掉：它仍在备份目录里，人工还能救回来。
    QVERIFY(QDir(backup).exists());
    QVERIFY(QFile::exists(QDir(backup).filePath(QStringLiteral("old.txt"))));
}

// 腾目标之前，备份目录里的上次半成品删不掉：必须停下，不能把当前版本挪走。
void UpdateInstallTest::publishReportsCleanupFailureWhenBackupResidueCannotBeRemoved()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    QVERIFY(writeFile(target, QStringLiteral("old.txt"), QByteArray("old")).size() > 0);
    const QString backup = target + QStringLiteral(".old");
    QVERIFY(writeFile(backup, QStringLiteral("stale.txt"), QByteArray("stale")).size() > 0);

    auto ops = defaultInstallFsOps();
    ops.removeTree = [&backup](const QString &path) {
        return path == backup ? false : QDir(path).removeRecursively();
    };

    const auto result = core::update::publishStagedDirectoryWithOps(staging, target, ops);
    QCOMPARE(result.verdict, core::update::InstallVerdict::CleanupFailed);
    QCOMPARE(result.detail, backup);
    // 当前版本原封不动：清理失败时绝不能已经把它移走。
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("old.txt"))));
    QVERIFY(QDir(staging).exists());
}

// 新版本已经落地，但旧版本备份删不掉：落地本身成功，仍要显式报清理失败。
void UpdateInstallTest::publishReportsCleanupFailureWhenRenamedBackupCannotBeRemoved()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    QVERIFY(writeFile(target, QStringLiteral("old.txt"), QByteArray("old")).size() > 0);
    const QString backup = target + QStringLiteral(".old");

    auto ops = defaultInstallFsOps();
    ops.removeTree = [&backup](const QString &path) {
        return path == backup ? false : QDir(path).removeRecursively();
    };

    const auto result = core::update::publishStagedDirectoryWithOps(staging, target, ops);
    QCOMPARE(result.verdict, core::update::InstallVerdict::CleanupFailed);
    QCOMPARE(result.detail, backup);
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("new.txt"))));
    QVERIFY(QDir(backup).exists());
}

// A3：取消/析构后的落盘任务不得再动安装目录——写入边界检查先行。
void UpdateInstallTest::publishAbortsAtWriteBoundaryWhenHostGone()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    QVERIFY(writeFile(target, QStringLiteral("old.txt"), QByteArray("old")).size() > 0);

    bool hostGone = true;
    const auto result = core::update::publishStagedDirectoryWithOps(
        staging, target, core::update::realInstallFsOps(), [&hostGone]() { return hostGone; });

    QCOMPARE(result.verdict, core::update::InstallVerdict::StagingMissing);
    QVERIFY(QDir(staging).exists());
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("old.txt"))));
    QVERIFY(!QFile::exists(QDir(target).filePath(QStringLiteral("new.txt"))));
}

void UpdateInstallTest::publishAbortAfterBackupRestoresOldVersion()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    QVERIFY(writeFile(target, QStringLiteral("old.txt"), QByteArray("old")).size() > 0);
    const QString backup = target + QStringLiteral(".old");

    // 第一次 abort 检查在备份前，必须放行；备份一建立就中止，验证恢复路径。
    const auto result = core::update::publishStagedDirectoryWithOps(
        staging, target, core::update::realInstallFsOps(),
        [&backup]() { return QDir(backup).exists(); });

    QCOMPARE(result.verdict, core::update::InstallVerdict::StagingMissing);
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("old.txt"))));
    QVERIFY(!QFile::exists(QDir(target).filePath(QStringLiteral("new.txt"))));
    QVERIFY(!QDir(backup).exists());
    QVERIFY(QDir(staging).exists());
}

// 拷贝路径成功后，暂存目录删不掉：下次更新会误判目录状态，也要独立报出来。
void UpdateInstallTest::publishReportsCleanupFailureWhenStagingRemovalFails()
{
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);
    const QString target = QDir(m_root).filePath(QStringLiteral("yuny_1.0"));
    QVERIFY(writeFile(target, QStringLiteral("old.txt"), QByteArray("old")).size() > 0);

    auto ops = defaultInstallFsOps();
    ops.renamePath = [&staging, &target](const QString &from, const QString &to) {
        // 只让暂存→目标失败，逼入拷贝路径；目标→备份仍然成功。
        return (from == staging && to == target) ? false : QDir().rename(from, to);
    };
    ops.removeTree = [&staging](const QString &path) {
        return path == staging ? false : QDir(path).removeRecursively();
    };

    const auto result = core::update::publishStagedDirectoryWithOps(staging, target, ops);
    QCOMPARE(result.verdict, core::update::InstallVerdict::CleanupFailed);
    QCOMPARE(result.detail, staging);
    QVERIFY(QFile::exists(QDir(target).filePath(QStringLiteral("new.txt"))));
}

// 取消/退出/迟到回调走同一个清理口：包与暂存目录都要删掉。
void UpdateInstallTest::discardArtifactsRemovesPackageAndStaging()
{
    const QString packagePath = writeFile(m_root, QStringLiteral("yuny.zip"), QByteArray("package"));
    QVERIFY(!packagePath.isEmpty());
    const QString staging = QDir(m_root).filePath(QStringLiteral("staging"));
    QVERIFY(writeFile(staging, QStringLiteral("new.txt"), QByteArray("new")).size() > 0);

    const auto result = core::update::discardUpgradeArtifacts(packagePath, staging);
    QVERIFY(result.ok);
    QVERIFY(result.detail.isEmpty());
    QVERIFY(!QFile::exists(packagePath));
    QVERIFY(!QDir(staging).exists());
}

// 同一路径可能被多条收尾路径重复清理；空路径与不存在的路径都不能报错。
void UpdateInstallTest::discardArtifactsIsIdempotent()
{
    const auto first = core::update::discardUpgradeArtifacts(QString(), QString());
    QVERIFY(first.ok);
    QVERIFY(first.detail.isEmpty());

    const QString missing = QDir(m_root).filePath(QStringLiteral("never-existed"));
    const auto second = core::update::discardUpgradeArtifacts(missing, missing);
    QVERIFY(second.ok);
    QVERIFY(second.detail.isEmpty());
}

// 拷贝失败必须被报出来，并指出是哪个文件。
//
// 旧实现忽略 QFile::copy 的返回值：磁盘满、权限不足都会被静默吞掉。
void UpdateInstallTest::copyDirectoryReportsFailingFile()
{
    const QString src = QDir(m_root).filePath(QStringLiteral("src"));
    QVERIFY(writeFile(src, QStringLiteral("a.txt"), QByteArray("a")).size() > 0);

    // 目标已存在同名文件：QFile::copy 不会覆盖，直接失败。
    const QString dst = QDir(m_root).filePath(QStringLiteral("dst"));
    QVERIFY(writeFile(dst, QStringLiteral("a.txt"), QByteArray("existing")).size() > 0);

    QString failed;
    const bool ok = core::update::copyDirectoryChecked(src, dst, &failed);
    QVERIFY(!ok);
    QVERIFY(!failed.isEmpty());
    QVERIFY(failed.contains(QStringLiteral("a.txt")));
}

// 版本指针：记录"当前应当运行哪个版本"，用于回滚。
void UpdateInstallTest::versionPointerRoundTrips()
{
    QVERIFY(core::update::writeVersionPointer(m_root, QStringLiteral("yuny_1.0"), nullptr));
    QCOMPARE(core::update::readVersionPointer(m_root), QStringLiteral("yuny_1.0"));

    // 覆盖写：回滚就是把指针改回旧目录名。
    QVERIFY(core::update::writeVersionPointer(m_root, QStringLiteral("yuny_0.9"), nullptr));
    QCOMPARE(core::update::readVersionPointer(m_root), QStringLiteral("yuny_0.9"));
}

void UpdateInstallTest::versionPointerMissingReadsEmpty()
{
    QVERIFY(core::update::readVersionPointer(QDir(m_root).filePath(QStringLiteral("empty"))).isEmpty());
}

// 待确认标记：更新落地后、新版本确认可用之前，这段时间记在磁盘上。
void UpdateInstallTest::pendingUpdateRoundTrips()
{
    core::update::PendingUpdate pending;
    pending.targetDir = QStringLiteral("yuny_1.1");
    pending.previousDir = QStringLiteral("yuny_1.0");

    QVERIFY(core::update::writePendingUpdate(m_root, pending, nullptr));

    const auto read = core::update::readPendingUpdate(m_root);
    QVERIFY(read.isValid());
    QCOMPARE(read.targetDir, QStringLiteral("yuny_1.1"));
    QCOMPARE(read.previousDir, QStringLiteral("yuny_1.0"));
}

void UpdateInstallTest::pendingUpdateMissingReadsEmpty()
{
    const auto read = core::update::readPendingUpdate(m_root);
    QVERIFY(!read.isValid());
    QVERIFY(read.targetDir.isEmpty());
}

// 没有待确认的更新时，清理也必须成功（幂等）：启动路径上它可能被调多次。
void UpdateInstallTest::pendingUpdateCanBeCleared()
{
    core::update::PendingUpdate pending;
    pending.targetDir = QStringLiteral("yuny_1.1");
    pending.previousDir = QStringLiteral("yuny_1.0");
    QVERIFY(core::update::writePendingUpdate(m_root, pending, nullptr));

    QVERIFY(core::update::clearPendingUpdate(m_root));
    QVERIFY(!core::update::readPendingUpdate(m_root).isValid());
    // 再清一次也不该报错。
    QVERIFY(core::update::clearPendingUpdate(m_root));
}

// 格式不认识的标记当作"没有标记"：宁可不做回滚，也不要按半个含义回滚。
void UpdateInstallTest::pendingUpdateRejectsUnknownFormat()
{
    QVERIFY(writeFile(m_root, QStringLiteral(".yunying_pending"),
                      QByteArray("v9:something\nelse\n")).size() > 0);
    QVERIFY(!core::update::readPendingUpdate(m_root).isValid());
}

// 安装根目录：程序跑在自己的版本目录里，根是它的上一级。
void UpdateInstallTest::installRootIsParentOfVersionDir()
{
    const QString root = core::update::installRootFrom(
        QDir(m_root).filePath(QStringLiteral("yuny_1.0")));
    QCOMPARE(root, QDir(m_root).absolutePath());
}

void UpdateInstallTest::installRootLayoutsAvoidReadOnlyAppDirs()
{
    const QString appDir = QDir(m_root).filePath(QStringLiteral("yuny.app/Contents/MacOS"));
    const QString dataRoot = QDir(m_root).filePath(QStringLiteral("user-data"));

    const QString appImage = core::update::installRootFrom(
        appDir, core::update::InstallRootLayout::AppImageUserData, dataRoot);
    const QString macApp = core::update::installRootFrom(
        appDir, core::update::InstallRootLayout::MacAppSupport, dataRoot);
    QCOMPARE(appImage, QDir(dataRoot).filePath(QStringLiteral("yuny/updates")));
    QCOMPARE(macApp, appImage);
    // 两种只读布局都不得把版本目录写回 .app 包内。
    QVERIFY(!appImage.contains(QStringLiteral(".app/")));
    QVERIFY(!macApp.contains(QStringLiteral(".app/")));

    const QString legacy = core::update::installRootFrom(
        appDir, core::update::InstallRootLayout::VersionedSibling, dataRoot);
    QCOMPARE(legacy, QDir::cleanPath(QDir(appDir).absolutePath() + QStringLiteral("/..")));
}

// 落地路径必须在 canonical root 之内：../ 逃出、前缀冒充、根目录本身
// 以及指向外部的符号链接全部拒绝。
void UpdateInstallTest::pathContainmentRejectsEscape()
{
    const QString inside = QDir(m_root).filePath(QStringLiteral("yuny_1.2.3"));
    QVERIFY(core::update::isPathInsideInstallRoot(m_root, inside));

    // 目录还不存在时也必须能判：暂存目录是 mkpath 之前检查的。
    const QString staging = QDir(m_root).filePath(QStringLiteral(".staging_1.2.3"));
    QVERIFY(core::update::isPathInsideInstallRoot(m_root, staging));

    QVERIFY(!core::update::isPathInsideInstallRoot(m_root, m_root));
    QVERIFY(!core::update::isPathInsideInstallRoot(
        m_root, QDir(m_root).filePath(QStringLiteral("x/../../evil"))));
    // m_root 的兄弟目录：字符串前缀相同，但不是子目录。
    QVERIFY(!core::update::isPathInsideInstallRoot(m_root, m_root + QStringLiteral("2/evil")));

    const QString outside = QDir(m_dir.path()).filePath(QStringLiteral("outside"));
    QVERIFY(QDir().mkpath(outside));
    const QString link = QDir(m_root).filePath(QStringLiteral("yuny_1.2.4"));
#ifdef Q_OS_WIN
    // Windows 创建目录符号链接需要额外权限；这里只验证 Unix 行为。
    Q_UNUSED(link);
#else
    QVERIFY(QFile::link(outside, link));
    QVERIFY(!core::update::isPathInsideInstallRoot(m_root, link));
#endif
}

// H3：AppImage/macOS 新布局的安装根在首次更新前并不存在，
// 路径包含判定仍须接受其下的暂存目录与目标版本目录，并拒绝外部路径。
void UpdateInstallTest::pathContainmentAllowsMissingInstallRoot()
{
    const QString missingRoot = QDir(m_dir.path()).filePath(
        QStringLiteral("not-created-yet/yuny/updates"));
    QVERIFY(!QDir(missingRoot).exists());
    const QString staging = QDir(missingRoot).filePath(QStringLiteral(".staging_1.2.3"));
    const QString target = QDir(missingRoot).filePath(QStringLiteral("yuny_1.2.3"));
    QVERIFY(core::update::isPathInsideInstallRoot(missingRoot, staging));
    QVERIFY(core::update::isPathInsideInstallRoot(missingRoot, target));
    QVERIFY(!core::update::isPathInsideInstallRoot(missingRoot, missingRoot));
    QVERIFY(!core::update::isPathInsideInstallRoot(
        missingRoot, QDir(m_dir.path()).filePath(QStringLiteral("outside/evil"))));
}

QTEST_APPLESS_MAIN(UpdateInstallTest)

#include "tst_update_install.moc"
