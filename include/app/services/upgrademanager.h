#ifndef UPGRADEMANAGER_H
#define UPGRADEMANAGER_H
#include <QFutureWatcher>
#include <QPointer>
#include <QProcess>
#include <QProgressDialog>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <memory>

#include "app/services/iupgradecontroller.h"
#include "core/flow/request_token.h"
#include "app/services/upgradelauncher.h"
#include "app/state/upgradestatemachine.h"
#include "core/update/update_install.h"

struct FileSizeFmt {
    int main;
    int decimal;
    QString sizeUnit;
};

namespace net { class NetworkExecutor; }
class ISupportService;
namespace core { class LogBus; }

class UpgradeManager : public QObject, public IUpgradeController
{
    Q_OBJECT
public:
    // log 是日志总线：升级失败的原因（地址被拒、摘要不匹配、落地失败）必须
    // 让用户看得见，不能只进 stderr。
    explicit UpgradeManager(net::NetworkExecutor *executor, ISupportService *support,
                            core::LogBus *log, QObject *parent = nullptr);
    ~UpgradeManager() override;
    // 升级包的下载进度/失败/完成事件由升级管理器自己订阅。
    void wireServiceEvents() override;
    // 当前状态：诊断与测试用；守卫本身在状态机里，不看对话框指针。
    app::UpgradeState upgradeState() const { return m_state.state(); }
    QString fileNameFromUrl(const QString &url);
    struct FileSizeFmt fileSizeToHumanNice(qint64 size);
    void setNewVersion(const QString &newVer) override;
    void setUpgradeUrl(const QString &url) override;
    // 服务端返回的包 SHA-256（十六进制）。有值时必须匹配，否则拒绝安装。
    void setExpectedSha256(const QString &hash) override;
    // 清单能不能用：下载地址在允许名单内、传输受控、摘要存在且格式合法。
    bool manifestAcceptable(const QString &downloadUrl, const QString &sha256) const override;
    void prepareUpgrade() override;
    void cancelUpgrade();
    // 重置取消标志：新一轮升级开始时调用。每次 QtConcurrent 任务都携带当前令牌，
    // cancel/析构只置位，任务在真正动手前自查；令牌按值传进 lambda，工作线程
    // 不持有 this，迟到结果也进不了状态机。
    void resetCancelToken();
    // R2-P1-01：单调递增轮次号。download/digest/install 的异步回调按值捕获
    // 发起时的轮次，入口先校验 roundId == m_round；上一轮取消后新一轮复用
    // 同一状态时，旧轮的迟到回调不会误作用到新一轮（状态检查单独不足以区分）。
    quint64 currentRound() const { return m_round.value(); }
    // 安装阶段屏蔽进度框的 X/Esc 关闭，避免半安装状态被隐藏。
    bool eventFilter(QObject *watched, QEvent *event) override;
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void downloadFailed(const QUrl &url, quint64 roundId);
    // 下载完成：给出落盘文件的路径（不再传整包内容）。
    void downloadFinished(const QUrl &url, const QString &filePath, quint64 roundId);
    int startProcess(const QString &file);
    // 启动异步解压；校验通过后调用，不再阻塞 GUI 线程。
    void doUpgrade(const QString &fileName);
    // 解压结束（成功/失败/被取消）的续跑入口。
    void extractFinished(int exitCode, QProcess::ExitStatus status);
    void upgradeFinished();
    void downloadProgressInit(qint64 receivedBytes, qint64 lastTime);

signals:
    // 解压进度（0..100）：由 7za 的标准输出解析而来。
    void installProgress(int percent);

private:
    // 安装根目录：程序所在目录的上一级，每个版本一个子目录。
    QString installRoot() const;
    // 异步解压前的统一失败出口：落终态、清对话框、删包、提示。
    void abortInstall(const QString &message);
    // 校验/安装失败时的统一出口：落终态、清对话框、删包、提示。
    void rejectPackage(const QString &filePath, const QString &message);
    // 安装落地成功后的续跑：写版本指针、待确认标记、启动新版本。
    void completeInstall(const QString &package, const QString &targetDir,
                         const QString &previousDirName);
    // 统一清理本轮临时文件。包路径与暂存路径都按值传入：迟到的完成回调里
    // 成员可能已经被下一轮改写，只有回调携带的路径才是那一次的真实路径。
    void discardArtifacts(const QString &packagePath, const QString &stagingDir);
    // 解压被取消/失败时清掉半成品目录。
    void discardStaging();
    // 把"当前应当运行的版本"指回上一版本（回滚）。
    void rollbackToPreviousVersion(const QString &previousDirName);
    // 统一出口：日志总线可能没注入（例如不关心诊断的测试），此时静默丢弃。
    void postLog(const QString &message) const;

    net::NetworkExecutor *m_executor = nullptr;

    // 新版本启动策略（detached，可独立测试；见 M9/H3）。
    app::UpgradeLauncher m_launcher;

    ISupportService *m_support = nullptr;
    // 日志总线：升级过程的诊断统一走它。
    core::LogBus *m_log = nullptr;
    // 流程状态：不再用 updatePd 是否为空代替"是否在进行"。
    app::UpgradeStateMachine m_state;
    // T8：QPointer 托管。delete 后自动置空，避免提前 return 或析构路径中的悬空访问；
    // 释放仍由 upgradeFinished() 单一出口负责（UpgradeManager 非 QWidget，无法父子树托管）。
    QPointer<QProgressDialog> updatePd;
    QProcess *m_extractProcess = nullptr;
    // QtConcurrent 校验/安装任务的取消令牌。堆分配 + 值捕获进 lambda：
    // Cancel 时只置位，任务在动手前检查；工作线程不捕获 this，对象析构后
    // 即便任务还没排到，也不会解引用已析构的 UpgradeManager。
    std::shared_ptr<std::atomic<bool>> m_cancelToken = std::make_shared<std::atomic<bool>>(false);
    // R2-P1-01：单调递增轮次号，只在 GUI 线程读写；异步回调按值捕获比对。
    core::flow::Epoch m_round;
    // 安装阶段冻结的轮次：doUpgrade 时存，extractFinished 创建 install watcher
    // 时按值捕获（解压是异步的，不能用当时的 m_round）。
    core::flow::Epoch m_installRound;
    // A3：宿主存活令牌。安装任务只捕获 weak_ptr，在每个写入边界检查；
    // 析构时 reset 让 weak.lock() 失败，即使取消令牌设置稍晚也不会继续写目录。
    std::shared_ptr<std::atomic<bool>> m_hostAlive = std::make_shared<std::atomic<bool>>(true);
    // SHA-256 校验与安装落地在线程池执行；GUI 只消费完成事实。
    QFutureWatcher<bool> *m_digestWatcher = nullptr;
    QFutureWatcher<core::update::InstallResult> *m_installWatcher = nullptr;
    // 异步解压期间的落地上下文：回调回来时要接着用这些值。
    QString m_pendingPackage;
    QString m_stagingDir;
    QString m_targetDir;
    QString m_previousDirName;
    QString downloadFileName;
    QString newVersion;
    QString upgradeUrl;
    QString expectedSha256;
    qint64 lastDownloadTime;
    qint64 lastBytesReceived;
    struct FileSizeFmt lastSizeInSec;
    // 升级专属线程池：只承载本模块的摘要校验与安装落地，析构时随本对象回收，
    // 不再让网络栈 shutdown() 被全局 QThreadPool::waitForDone() 拖住。
    // 声明在最后，确保析构时先于本对象其它成员等待任务收尾。
    QThreadPool m_workPool;
};

#endif // UPGRADEMANAGER_H
