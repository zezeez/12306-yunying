#ifndef CORE_UPDATE_UPDATE_INSTALL_H
#define CORE_UPDATE_UPDATE_INSTALL_H

#include <QString>

#include <atomic>
#include <functional>
#include <memory>

namespace core::update {

// 更新包的大小上限（字节）。
//
// 旧实现没有上限：整个包 readAll 进内存，异常服务端能让客户端把内存吃光。
// 正常更新包在几十 MB 量级，256 MB 足够宽松。
constexpr qint64 kMaxUpdatePackageBytes = 256LL * 1024 * 1024;

// 安装根目录的布局。默认实现按平台和启动形态选择，测试可用显式布局
// 在三平台上都验证同一套路径语义，而不必真的装到只读 AppImage 挂载里。
enum class InstallRootLayout {
    VersionedSibling,   // Windows / 普通桌面安装：版本目录的上一级
    AppImageUserData,   // Linux AppImage：程序目录只读，版本放用户数据目录
    MacAppSupport,      // macOS 签名 .app：不写包内，放 ~/Library/Application Support
};

// 安装根目录：版本指针、待确认标记、更新落地都只能指同一个根。
// userDataRoot 非空时作为用户数据根（测试注入）；为空时按平台取标准路径。
QString installRootFrom(const QString &applicationDirPath,
                        InstallRootLayout layout,
                        const QString &userDataRoot = QString());

// 默认布局：Windows 保持旧行为；Linux 仅在 AppImage 下改用用户数据目录；
// macOS 的 .app 包改用用户可写位置，避免写坏签名包。
QString installRootFrom(const QString &applicationDirPath);

// 候选路径是否严格位于安装根目录之内。
//
// 服务端下发的版本号会拼进多个落地路径。即使版本号本身已经做了格式校验，
// 落地前仍用 canonicalFilePath() 再做一次 containment 检查：符号链接、
// 路径规范化差异都不能把写操作带到安装根之外。
// root 与 candidate 都必须能解析成已存在的绝对路径；candidate == root 不算
// "位于根内"，避免把根目录本身当成版本目录删掉。
bool isPathInsideInstallRoot(const QString &installRoot, const QString &candidate);

// 更新包怎么落到安装目录。
//
// 旧实现的问题（审查报告 Medium 第 9 条）：
//   * 整个更新包 readAll 进内存，峰值是包大小的两倍，而且没有上限——
//     异常服务端能让客户端把内存吃光；
//   * 摘要是对内存里的字节算的，不是对落盘的文件算的；
//   * 解压到系统临时目录，而临时目录与安装目录常常不在同一个卷上，
//     rename 失败后退化成逐文件拷贝；
//   * 那个拷贝不检查 QFile::copy 的返回值——磁盘满、权限不足会被静默吞掉，
//     然后照样去启动"更新后的进程"，启动的是半截文件；
//   * 上一版本的目录没有明确的保留与回滚约定。
//
// 现在落地拆成三段，每段都能单独测：
//   1. 下载：net 层流式落盘，写入超过上限就中止（net::LimitedFileWriter）；
//   2. 校验：core::update::digestMatchesFile 对落盘文件流式算 SHA-256；
//   3. 落地：暂存目录放在安装目录同一卷下，rename 原子替换；万一仍然跨卷，
//      退化成逐文件拷贝，且每一个文件的拷贝结果都检查。

// 落地的结论。
enum class InstallVerdict {
    Ok,
    StagingMissing,  // 暂存目录不存在（解压没成功，或被人删了）
    RenameFailed,    // 目标目录腾不出来：旧目录移不走
    CopyFailed,      // 逐文件拷贝失败（detail 给出失败的文件名）
    RestoreFailed,   // P3-6：拷贝失败后旧版本没能恢复（detail 给出备份/目标路径）
    CleanupFailed,   // P3-6：暂存/备份清理失败，磁盘上仍有半成品
};

// 落地的结果。
struct InstallResult {
    InstallVerdict verdict = InstallVerdict::Ok;
    QString detail;      // 失败原因的事实描述（措辞由界面层翻译）
    QString targetDir;   // 落地后的目录
};

// 逐文件拷贝目录。
//
// 旧实现忽略 QFile::copy 的返回值：拷贝失败（磁盘满、权限不足）会被静默吞掉，
// 目录看上去"装好了"，实际是半截的。这里任何一个文件失败都返回 false，
// failedFile 给出失败的文件名。
bool copyDirectoryChecked(const QString &from, const QString &to, QString *failedFile);

// 把暂存目录放到目标位置。
//
// 优先走 rename：同卷时它是原子的——要么整个目录换过去，要么什么都没变，
// 不会留下半成品目录。跨卷时 rename 失败，退化成逐文件拷贝，且每一步都检查
// 结果；拷贝失败会把已经拷进去的部分删掉，并恢复被移开的旧目录。
InstallResult publishStagedDirectory(const QString &stagingDir, const QString &targetDir);

// 测试注入点：把目录删除/改名替换成可控失败，用来验证回滚与清理的失败终态。
// 生产路径不要直接用它——默认实现才是真实的 QDir 文件系统操作。
struct InstallFsOps {
    std::function<bool(const QString &)> removeTree;
    std::function<bool(const QString &, const QString &)> renamePath;
    std::function<bool(const QString &, const QString &)> copyFile;
};
// A3：shouldAbort 在每个破坏性写入边界前被调用；返回 true 表示宿主已析构或
// 本轮已取消（应当中止），函数立即以 StagingMissing 终态返回，不再改安装目录。
//
// hostAliveShouldAbort 把「宿主存活令牌 → 是否中止」的判定收敛成一处纯函数：
// 令牌是 shared_ptr<atomic<bool>>，true 表示宿主存活；宿主析构时 reset()，
// weak_ptr.lock() 失败；也可在退出前显式 store(false) 主动叫停安装。
// 返回 true 的条件是「宿主已析构（weak 失效）或显式置为 false」。
// 注意语义方向：宿主存活时必须返回 false（继续安装），切勿写反。
bool hostAliveShouldAbort(const std::weak_ptr<std::atomic<bool>> &hostAlive);

InstallResult publishStagedDirectoryWithOps(const QString &stagingDir, const QString &targetDir,
                                            const InstallFsOps &ops,
                                            const std::function<bool()> &shouldAbort = {});

// 真实文件系统的 InstallFsOps（QDir/QFile 操作）。通常由
// publishStagedDirectory() 内部使用；调用方需要附加取消检查时取它再包一层。
InstallFsOps realInstallFsOps();

// 清理一轮更新留下的临时文件：包文件与暂存目录。
//
// 取消/退出/迟到的完成回调都要走这里。路径必须显式传入：迟到信号的 filePath
// 还没写进成员，只清成员会漏掉这个包。两个路径彼此独立，一个失败另一个照样
// 尝试；detail 只给失败路径的事实，措辞留给界面层。空路径与已不存在的路径
// 都算成功，调用点可以无条件重复调用（幂等）。
struct CleanupResult {
    bool ok = true;
    QString detail;
};
CleanupResult discardUpgradeArtifacts(const QString &packagePath, const QString &stagingDir);

// 版本指针：记录"当前应当运行哪个版本目录"。
//
// 更新成功后写入新版本；新版本起不来时改回旧版本——这就是回滚。
// 旧版本的目录本身不删除，回滚时直接可用。
QString versionPointerPath(const QString &installRoot);
bool writeVersionPointer(const QString &installRoot, const QString &dirName, QString *error);
QString readVersionPointer(const QString &installRoot);

// 待确认的更新。
//
// 更新包落地之后、新版本真正跑起来之前，这段时间是"悬着的"：
// 新版本可能起不来（缺依赖、初始化就崩），而此时旧版本目录必须还在、
// 版本指针必须能退回去。这个标记把这段悬空期记在磁盘上：
//   * 落地成功、启动新版本之前写下它；
//   * 新版本走到"确认可用"时删掉它；
//   * 下次启动时它还在，就说明上一次更新没有走完——按它回滚。
struct PendingUpdate {
    QString targetDir;    // 正在切向的新版本目录名
    QString previousDir;  // 走不通时退回来的版本目录名

    bool isValid() const { return !targetDir.isEmpty(); }
};

QString pendingUpdatePath(const QString &installRoot);
bool writePendingUpdate(const QString &installRoot, const PendingUpdate &pending, QString *error);
PendingUpdate readPendingUpdate(const QString &installRoot);
bool clearPendingUpdate(const QString &installRoot);

} // namespace core::update

#endif // CORE_UPDATE_UPDATE_INSTALL_H
