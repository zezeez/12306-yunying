#ifndef NET_CDN_CDNPROXY_H
#define NET_CDN_CDNPROXY_H

#include <QByteArray>
#include <QList>
#include <QNetworkProxy>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#include "core/flow/request_token.h"

class QNetworkProxyQuery;
class QProcess;
class QTimer;

namespace core {
class LogBus;
}

namespace net::cdn {

// 本地 CONNECT 代理只服务 12306 主域：URL / Host / SNI / 证书校验全由 QNAM
// 按原域名处理，代理只在 TCP 层把流量送到用户选择的 IP。
inline constexpr char kTargetHost[] = "kyfw.12306.cn";
inline constexpr quint16 kTargetPort = 443;
inline constexpr quint16 kDefaultProxyPort = 8899;
inline constexpr int kMaxAddresses = 64;

// R2-P1-07：助手 listen 成功后向 stdout 输出的就绪握手前缀（"READY <port>"）。
// Controller 只有解析到本轮端口的 READY 才把 runtime 置 enabled，消除
// "started 已到但助手尚未 listen"时 QNAM 连接被拒的窗口。
inline constexpr char kReadyToken[] = "READY";

struct Config
{
    bool enabled = false;
    quint16 port = kDefaultProxyPort;
    QStringList addresses;
};

// 协议层解析：一行一个 IP，忽略空行与 # 注释，去重并拒绝环回/组播/未指定地址。
// port 越界时回退默认端口并写入 error；启用但没有可用 IP 也算配置错误。
Config parseConfig(const QString &ipText, bool enabled, int port, QString *error = nullptr);

// QNAM 与子进程之间的只读桥：queryProxy() 在网络线程调用，这里只放原子值。
class Runtime : public QObject
{
    Q_OBJECT
public:
    explicit Runtime(QObject *parent = nullptr);

    bool enabled() const;
    quint16 port() const;
    void setState(bool enabled, quint16 port);
    // T10：一次原子读取 {enabled, port}，供 ProxyFactory 用一致快照判定。
    // 返回编码值，低 16 位是端口，bit16 是 enabled。
    quint32 stateBits() const;
    static bool enabledOf(quint32 bits) { return (bits & 0x10000u) != 0; }
    static quint16 portOf(quint32 bits) { return static_cast<quint16>(bits & 0xffffu); }

private:
    // T10：用单个原子表达一个状态。两个 relaxed 原子在弱内存序架构上可能
    // 读到 enabled=true 而 port 仍是旧值；单原子 release/acquire 消除该窗口。
    std::atomic<quint32> m_state{kDefaultProxyPort};
};

// 只拦截目标域名；其他请求（含本地代理地址本身）保持 NoProxy。
class ProxyFactory : public QNetworkProxyFactory
{
public:
    explicit ProxyFactory(const Runtime *runtime);

    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery &query = QNetworkProxyQuery()) override;

private:
    const Runtime *m_runtime = nullptr;
};

// 网络线程内的子进程控制器。启动参数携带端口与 IP 列表，配置变化即重启子进程；
// 关闭 CDN 时先 terminate，再 kill 兜底，确保端口被释放。
class Controller : public QObject
{
    Q_OBJECT
public:
    Controller(Runtime &runtime, core::LogBus *log, QString program = QString(),
               QObject *parent = nullptr);
    ~Controller() override;

    Controller(const Controller &) = delete;
    Controller &operator=(const Controller &) = delete;

    void apply(const Config &config);
    void stop();

    bool isRunning() const;
    QString lastError() const;
    QString programPath() const;

    // M-7：代理生命周期观察者。ready=true 只在本轮配置的子进程完成 READY
    // 握手时发出（含热更新后助手的再次 READY 确认）；ready=false 在找不到
    // 助手/启动失败/就绪超时/子进程异常退出时发出。detail 是事实性原因。
    // 显式 stop() 与配置替换引发的终止不通知——那些不是失败。
    // 只在网络线程调用。
    using StateNotifier = std::function<void(bool ready, const QString &detail)>;
    void setStateNotifier(StateNotifier notifier) { m_stateNotifier = std::move(notifier); }

    // 测试注入点：返回由其所属父对象持有的 QProcess，供假进程模拟"启动失败/挂起"。
    // 返回空则用真实 QProcess（生产路径）。程序路径仍走 programPath() 的存在性检查，
    // 因此注入的假进程不改变 QFileInfo::exists 的前置条件。
    using ProcessFactory = std::function<QProcess *(QObject *parent)>;
    void setProcessFactory(ProcessFactory factory) { m_processFactory = std::move(factory); }
    // 启动动作注入：假进程不真正拉起可执行文件，而是按需发 started/errorOccurred，
    // 用来模拟"启动失败"与"挂起不响应"两条路径。
    using ProcessStarter = std::function<void(QProcess *, const QString &, const QStringList &)>;
    void setProcessStarter(ProcessStarter starter) { m_processStarter = std::move(starter); }
    // stdout 读取注入：默认读真实 QProcess stdout。测试用假进程无法向 QProcess
    // 内部缓冲塞数据时，注入返回预设 READY 文本，验证就绪握手（R2-P1-07）。
    using StdoutReader = std::function<QByteArray(QProcess *, quint16)>;
    void setStdoutReader(StdoutReader reader) { m_stdoutReader = std::move(reader); }
    // 启动超时可注入，测试不必真的等 3 秒。
    void setStartTimeoutMs(int ms) { m_startTimeoutMs = ms; }
    // M-04：终止宽限与 kill 等待预算可注入，测试不必真的等 1.5s / 2s。
    void setTerminateGraceMsForTest(int ms) { m_terminateGraceMs = ms; }
    void setKillWaitBudgetMs(int ms) { m_killWaitBudgetMs = ms; }
    // 单测专用：伪造 QProcess::state()，确定性复现「kill 后进程仍存活」路径。
    using ProcessStateProbe = std::function<QProcess::ProcessState(QProcess *)>;
    void setProcessStateProbeForTest(ProcessStateProbe probe) {
        m_processStateProbe = std::move(probe);
    }
    // 配置下发注入点：把配置写进子进程 stdin 管道。默认直接写 QProcess::stdin；
    // 单测注入假实现，记录下发的命令内容而不真正写管道。
    using ConfigSender = std::function<void(QProcess *, const QByteArray &)>;
    void setConfigSenderForTest(ConfigSender sender) { m_configSender = std::move(sender); }
    // M-14：进程生命周期适配层（state/terminate/kill/exitStatus/exitCode）。
    // 生产路径直接委托 QProcess；单测注入 FakeProcess 的状态机，使 Running 状态、
    // 宽限计时、kill 兜底、waitAfterKill 轮询与异常退出判定都真正执行，
    // 不再恒走 NotRunning 快捷分支或 NormalExit/0 的默认分支。
    struct ProcessLifecycle
    {
        std::function<QProcess::ProcessState(QProcess *)> state;
        std::function<void(QProcess *)> terminate;
        std::function<void(QProcess *)> kill;
        std::function<QProcess::ExitStatus(QProcess *)> exitStatus;
        std::function<int(QProcess *)> exitCode;
    };
    void setProcessLifecycleForTest(ProcessLifecycle lifecycle) {
        m_processLifecycle = std::move(lifecycle);
    }

private:
    // H2：显式区分「没有进程」与「旧进程正在终止」。空指针不能兼任两者，
    // 否则连续 apply 会在旧进程仍占端口时同步启动新进程。
    enum class Phase { Idle, Stopping, Running };

    void writeLog(const QString &message) const;
    // M-7：把生命周期事件转发给 m_stateNotifier（观察者缺失时零开销跳过）。
    void notifyState(bool ready, const QString &detail) const;
    QProcess::ProcessState stateOf(QProcess *process) const;
    void terminateOf(QProcess *process) const;
    void killOf(QProcess *process) const;
    QProcess::ExitStatus exitStatusOf(QProcess *process) const;
    int exitCodeOf(QProcess *process) const;
    // 事件驱动终止：terminate() 后靠 finished / 超时兜底 kill，绝不在网络线程 waitFor*。
    void terminateProcess();
    void onProcessFinished(QProcess *process, int generation);
    // 旧进程终止完成（finished 或 kill 兜底）的统一收口：回收对象、回到 Idle、
    // 再启动待应用配置。restartScheduled 防止同一进程重复触发。
    void onTerminatedFinished(QPointer<QProcess> process,
                              const std::shared_ptr<bool> &restartScheduled,
                              bool fromKillFallback = false);
    // R2-P1-05：kill 后轮询确认进程真正退出再收口，避免 deleteLater 触发
    // ~QProcess 隐式 waitForFinished 阻塞网络线程、或新进程抢占未释放的端口。
    void waitAfterKill(const QPointer<QProcess> &process,
                       const std::shared_ptr<bool> &restartScheduled);
    // 统一回收：断连、清指针、deleteLater。finished 与 kill 兜底都必须走这里（M1）。
    void finalizeProcess(const QPointer<QProcess> &process);
    // 启动新进程的实际动作（从 apply 抽出，供 finished 回调复用）。
    void startProcess(const Config &config);
    // 通过 stdin 管道把新配置下发给已在运行的子进程（配置变化不重启）。
    void sendConfigToChild(const Config &config);
    // 只允许从 Idle（无旧进程）或旧进程 finished 后调用；入口断言 m_process 为空。
    void startPendingConfig();
    void scheduleStartTimeout(QProcess *process, int generation);
    void clearStartTimeout();

    Runtime &m_runtime;
    core::LogBus *m_log = nullptr;
    QString m_program;
    QPointer<QProcess> m_process;
    Phase m_phase = Phase::Idle;
    QPointer<QProcess> m_terminatingProcess;
    std::shared_ptr<bool> m_restartScheduled;
    // P1-9：重启时先把新配置挂起，等旧进程 finished 后再启动；
    // 避免 Windows 下 terminate() 对无窗口 GUI 进程无效、旧进程仍占端口导致新进程失败。
    std::optional<Config> m_pendingConfig;
    core::flow::RoundToken m_pendingGeneration;
    QString m_lastError;
    // 进程代次：apply/stop 递增，回调捕获代次，过期事件一律忽略。
    core::flow::RoundToken m_generation;
    // 启动超时：从 start() 起 3s 总预算（L-8：started 不重置也不撤销），
    // 只有 READY 握手到达才撤销；超时则 kill 掉未就绪的进程。
    QTimer *m_startTimer = nullptr;
    // R2-P1-05：kill 兜底后的轮询已等待毫秒数，每次 terminateProcess 重置。
    int m_killWaitElapsed = 0;
    bool m_killWaitWarned = false;     // M-04：预算耗尽告警只写一次
    int m_terminateGraceMs = 0;        // 0 表示用默认 kTerminateGraceMs
    int m_killWaitBudgetMs = 0;        // 0 表示用默认 kKillWaitBudgetMs
    ProcessStateProbe m_processStateProbe;
    ProcessLifecycle m_processLifecycle;
    // 子进程当前监听的端口：配置变化时端口不变才走管道热更新，不重启助手。
    quint16 m_childPort = 0;
    ConfigSender m_configSender;
    // M-7：生命周期观察者（见 setStateNotifier）。
    StateNotifier m_stateNotifier;
    // R2-P1-07：助手 stdout 的按行缓冲，处理 READY 握手的分片到达。
    QByteArray m_stdoutBuffer;
    ProcessFactory m_processFactory;
    ProcessStarter m_processStarter;
    StdoutReader m_stdoutReader;
    int m_startTimeoutMs = 0;  // 0 表示用默认 kStartTimeoutMs
};

} // namespace net::cdn

#endif // NET_CDN_CDNPROXY_H
