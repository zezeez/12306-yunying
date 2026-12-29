#include "net/cdn/cdnproxy.h"

#include "core/log/log_bus.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QNetworkProxyQuery>
#include <QProcess>
#include <QSet>
#include <QThread>
#include <QTimer>

#include <memory>

namespace net::cdn {

namespace {
// 启动/终止都不阻塞网络线程：用定时器兜底，超时才 kill。
constexpr int kStartTimeoutMs = 3000;
// T15：助手是无窗口 QCoreApplication，Windows 下 terminate() 的 WM_CLOSE 恒无效；
// 先关闭 stdin 管道触发助手 EOF 优雅退出，短宽限后直接 kill，不再固定空等 1.5s。
constexpr int kTerminateGraceMs = 120;
// R2-P1-05：kill 后轮询确认进程退出的节奏与预算。
constexpr int kKillPollMs = 20;
constexpr int kKillWaitBudgetMs = 2000;
// #10 / M-03：析构期有界等待辅助进程真正退出的预算。远小于 ~QProcess 隐式的
// waitForFinished(30000)，保证网络线程退出不被拖成半分钟；Windows 上 kill() 后
// 实测几十毫秒内回收。
constexpr int kDestructKillWaitMs = 1500;
// M-04：kill 预算耗尽后的低频轮询间隔（不再高频空转，也不启动新进程）。
constexpr int kKillPollExpiredMs = 200;
} // namespace

Config parseConfig(const QString &ipText, bool enabled, int port, QString *error)
{
    Config config;
    config.enabled = enabled;

    if (port >= 1 && port <= 65535) {
        config.port = static_cast<quint16>(port);
    } else if (error != nullptr) {
        *error = QObject::tr("代理端口必须在 1–65535 之间，已回退到默认端口 8899");
    }

    QSet<QString> seen;
    const QStringList lines = ipText.split(QLatin1Char('\n'));
    for (QString line : lines) {
        line = line.trimmed();
        const int comment = line.indexOf(QLatin1Char('#'));
        if (comment >= 0) {
            line = line.left(comment).trimmed();
        }
        if (line.isEmpty()) {
            continue;
        }

        QHostAddress address;
        // L-3：0.0.0.0 / ::（未指定地址）也要拒绝：Windows 上连 0.0.0.0:443
        // 等价于本机回环，会绕过「拒绝环回」的初衷。
        if (!address.setAddress(line) || address.isNull() || address.isLoopback()
            || address.isMulticast() || address.isBroadcast()
            || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6) {
            if (error != nullptr) {
                *error = QObject::tr("无效或不适合作为 CDN 节点的地址：%1").arg(line);
            }
            config.enabled = false;
            return config;
        }
        const QString canonical = address.toString();
        if (seen.contains(canonical)) {
            continue;
        }
        seen.insert(canonical);
        config.addresses.append(canonical);
        if (config.addresses.size() > kMaxAddresses) {
            if (error != nullptr) {
                *error = QObject::tr("CDN 节点最多支持 %1 个，已忽略后续地址").arg(kMaxAddresses);
            }
            config.enabled = false;
            return config;
        }
    }

    if (enabled && config.addresses.isEmpty()) {
        if (error != nullptr) {
            *error = QObject::tr("启用 CDN 时至少要填写一个 IP（每行一个）");
        }
        config.enabled = false;
    }
    return config;
}

Runtime::Runtime(QObject *parent)
    : QObject(parent)
{
}

quint32 Runtime::stateBits() const
{
    return m_state.load(std::memory_order_acquire);
}

bool Runtime::enabled() const
{
    return enabledOf(stateBits());
}

quint16 Runtime::port() const
{
    return portOf(stateBits());
}

void Runtime::setState(bool enabled, quint16 port)
{
    const quint32 bits = (enabled ? 0x10000u : 0u) | (port & 0xffffu);
    m_state.store(bits, std::memory_order_release);
}

ProxyFactory::ProxyFactory(const Runtime *runtime)
    : m_runtime(runtime)
{
}

QList<QNetworkProxy> ProxyFactory::queryProxy(const QNetworkProxyQuery &query)
{
    // T10：一次原子读取整份状态，enabled 与 port 必来自同一版本。
    const quint32 bits = m_runtime ? m_runtime->stateBits() : 0u;
    if (m_runtime == nullptr || !Runtime::enabledOf(bits)
        || query.peerHostName().compare(QLatin1String(kTargetHost), Qt::CaseInsensitive) != 0) {
        return { QNetworkProxy(QNetworkProxy::NoProxy) };
    }
    // L-21：助手只接受 CONNECT kyfw.12306.cn:443，其他端口/协议一律直连，
    // 否则会被本地代理拒绝（403）或误导向第三方节点。
    if (query.peerPort() != kTargetPort) {
        return { QNetworkProxy(QNetworkProxy::NoProxy) };
    }
    return { QNetworkProxy(QNetworkProxy::HttpProxy,
                           QLatin1String("127.0.0.1"), Runtime::portOf(bits)) };
}

Controller::Controller(Runtime &runtime, core::LogBus *log, QString program, QObject *parent)
    : QObject(parent)
    , m_runtime(runtime)
    , m_log(log)
    , m_program(std::move(program))
{
    // 父对象是 Controller（网络线程），定时器随对象在同线程起停。
    m_startTimer = new QTimer(this);
    m_startTimer->setSingleShot(true);
}

Controller::~Controller()
{
    // #10 / M-03：析构发生网络线程退出期，事件循环即将停止——正常 stop() 依赖的
    // finished/kill 兜底定时器不会再被派发，且 QProcess::state() 依赖事件派发更新，
    // 旧实现两段 1500ms msleep 轮询永远看不到 NotRunning，预算必然空转耗尽，
    // 让 GUI 线程在退出时固定卡顿约 3 秒。
    // 因此析构期直接 kill() 后用有界 waitForFinished(kDestructKillWaitMs) 同步确认
    // 退出（仅在析构期允许有界等待，事件循环路径仍严禁 waitFor*）。预算远小于
    // ~QProcess 隐式的 waitForFinished(30000)。
    m_generation.invalidate();
    clearStartTimeout();
    QPointer<QProcess> process = m_process ? m_process : m_terminatingProcess;
    if (process) {
        QObject::disconnect(process.data(), nullptr, nullptr, nullptr);
        if (stateOf(process.data()) != QProcess::NotRunning) {
            killOf(process.data());
            // L-6：必须检查等待结果。没退出就同步 delete 会触发 ~QProcess 隐式的
            // kill()+waitForFinished(30000)，而本析构在 BlockingQueuedConnection 里
            // 执行，GUI 线程会被冻结约半分钟。杀不掉时放弃同步回收，交由进程退出
            // 后由系统释放。
            if (!process->waitForFinished(kDestructKillWaitMs)) {
                writeLog(QObject::tr("CDN 代理子进程未能在 %1 ms 内退出，已放弃同步回收并安排延迟释放")
                             .arg(kDestructKillWaitMs));
                // T12：不能同步 delete（会触发 ~QProcess 隐式 waitForFinished(30000)），
                // 但也不能连 QProcess 对象一起泄漏；事件循环恢复时由 deleteLater 回收。
                process->deleteLater();
                m_pendingConfig.reset();
                m_restartScheduled.reset();
                m_runtime.setState(false, m_runtime.port());
                m_childPort = 0;
                return;
            }
        }
        // 已确认退出（或本就未运行）；析构期没有事件循环处理 DeferredDelete，
        // 无父对象的生产 QProcess 直接 delete，避免残留对象。
        if (process->parent() == nullptr) {
            delete process.data();
        } else {
            finalizeProcess(process);
        }
    }
    m_pendingConfig.reset();
    m_restartScheduled.reset();
    m_runtime.setState(false, m_runtime.port());
    m_childPort = 0;
}

void Controller::writeLog(const QString &message) const
{
    if (m_log != nullptr && !message.isEmpty()) {
        m_log->post(message);
    }
}

void Controller::notifyState(bool ready, const QString &detail) const
{
    if (m_stateNotifier) {
        m_stateNotifier(ready, detail);
    }
}

QProcess::ProcessState Controller::stateOf(QProcess *process) const
{
    if (process == nullptr) {
        return QProcess::NotRunning;
    }
    if (m_processStateProbe) {
        return m_processStateProbe(process);
    }
    return m_processLifecycle.state ? m_processLifecycle.state(process) : process->state();
}

void Controller::terminateOf(QProcess *process) const
{
    if (process == nullptr) {
        return;
    }
    if (m_processLifecycle.terminate) {
        m_processLifecycle.terminate(process);
    } else {
        process->terminate();
    }
}

void Controller::killOf(QProcess *process) const
{
    if (process == nullptr) {
        return;
    }
    if (m_processLifecycle.kill) {
        m_processLifecycle.kill(process);
    } else {
        process->kill();
    }
}

QProcess::ExitStatus Controller::exitStatusOf(QProcess *process) const
{
    if (process == nullptr) {
        return QProcess::NormalExit;
    }
    return m_processLifecycle.exitStatus ? m_processLifecycle.exitStatus(process)
                                         : process->exitStatus();
}

int Controller::exitCodeOf(QProcess *process) const
{
    if (process == nullptr) {
        return 0;
    }
    return m_processLifecycle.exitCode ? m_processLifecycle.exitCode(process)
                                       : process->exitCode();
}

QString Controller::programPath() const
{
    if (!m_program.isEmpty()) {
        return m_program;
    }
    QString path = QCoreApplication::applicationDirPath() + QLatin1String("/cdnproxy");
#ifdef Q_OS_WIN
    path += QLatin1String(".exe");
#endif
    return QDir::cleanPath(path);
}

void Controller::clearStartTimeout()
{
    if (m_startTimer != nullptr) {
        m_startTimer->stop();
        QObject::disconnect(m_startTimer, nullptr, nullptr, nullptr);
    }
}

void Controller::scheduleStartTimeout(QProcess *process, int generation)
{
    clearStartTimeout();
    if (m_startTimer == nullptr || process == nullptr) {
        return;
    }
    // 只认本代进程：过期进程即使迟迟不 started，也不能误杀新进程。
    QObject::connect(m_startTimer, &QTimer::timeout, this, [this, process, generation]() {
        if (!m_generation.isCurrent(generation) || process != m_process) {
            return;
        }
        m_lastError = QObject::tr("CDN 代理子进程启动超时：%1").arg(programPath());
        writeLog(m_lastError);
        // M-7：把超时事实报给观察者（NetworkStack 转成 StartFailed 终态）。
        notifyState(false, m_lastError);
        // 超时仍走事件驱动终止：不 waitForFinished。
        terminateProcess();
    });
    m_startTimer->start(m_startTimeoutMs > 0 ? m_startTimeoutMs : kStartTimeoutMs);
}

void Controller::finalizeProcess(const QPointer<QProcess> &process)
{
    if (!process) {
        return;
    }
    QObject::disconnect(process.data(), nullptr, nullptr, nullptr);
    if (m_process == process) {
        m_process.clear();
    }
    if (m_terminatingProcess == process) {
        m_terminatingProcess.clear();
    }
    // finished 与 kill 兜底都走这里，避免每次配置变更留下已结束的 QProcess（M1）。
    process->deleteLater();
}

void Controller::onProcessFinished(QProcess *process, int generation)
{
    // 报告点名的缺陷：旧进程晚退时不得改写新代理的 runtime。
    if (!m_generation.isCurrent(generation) || process != m_process) {
        return;
    }
    clearStartTimeout();
    const QProcess::ExitStatus status = exitStatusOf(process);
    const int code = exitCodeOf(process);
    if (status != QProcess::NormalExit || code != 0) {
        m_lastError = QObject::tr("CDN 代理子进程退出：code=%1 status=%2")
                          .arg(code).arg(int(status));
    }
    m_runtime.setState(false, m_runtime.port());
    m_childPort = 0;
    writeLog(m_lastError);
    // M-7：Running 期的子进程退出（含自身异常退出）对等待方是失败事实。
    // 显式 stop()/配置替换不走这里（terminateProcess 已断开并重接回调）。
    notifyState(false, m_lastError.isEmpty()
        ? QObject::tr("CDN 代理子进程已退出") : m_lastError);
    finalizeProcess(process);
    m_phase = Phase::Idle;
    startPendingConfig();
}

void Controller::onTerminatedFinished(QPointer<QProcess> process,
                                      const std::shared_ptr<bool> &restartScheduled,
                                      bool fromKillFallback)
{
    if (!restartScheduled || *restartScheduled) {
        return;
    }
    *restartScheduled = true;
    clearStartTimeout();
    finalizeProcess(process);
    m_restartScheduled.reset();
    m_phase = Phase::Idle;
    // H2：启动动作只从这里进入——旧进程已退出，端口已释放。
    // F19：kill 兜底路径下进程是刚被强杀（TerminateProcess 异步），端口可能
    // 尚未释放；立即启动新进程会绑定失败。延后一拍再启动，让 OS 回收端口，
    // finished 信号路径则已确认进程退出，可立即启动。
    if (fromKillFallback) {
        // 用 generation 快照防止这之间的新 apply/stop 让延迟启动误触发。
        const std::uint64_t generation = m_generation.value();
        QTimer::singleShot(0, this, [this, generation]() {
            if (!m_generation.isCurrent(generation)) {
                return;
            }
            startPendingConfig();
        });
        return;
    }
    startPendingConfig();
}

void Controller::terminateProcess()
{
    m_generation.invalidate();
    // L-7：kill 轮询预算与告警标志只在「确实开始新一轮终止」时重置；Stopping
    // 期间重入 apply()/stop() 不该把在途轮询的预算清零（否则又跑满一轮、
    // 重复告警）。
    if (m_phase != Phase::Stopping) {
        m_killWaitElapsed = 0;
        m_killWaitWarned = false;
    }
    clearStartTimeout();
    QPointer<QProcess> process = m_process;
    m_process = nullptr;
    m_runtime.setState(false, m_runtime.port());
    if (!process) {
        // H2：空指针可能意味着「旧进程仍在终止」。此时绝不能同步启动新进程，
        // 否则连续 apply 会让新旧代理争用同一端口；由旧进程的 finished 收口。
        if (m_phase != Phase::Stopping) {
            m_phase = Phase::Idle;
            startPendingConfig();
        }
        return;
    }

    m_phase = Phase::Stopping;
    m_terminatingProcess = process;
    // 先断开旧回调：终止途中的 error/finished 不再改写共享状态。
    QObject::disconnect(process.data(), nullptr, nullptr, nullptr);
    // 用 shared_ptr 而非栈引用：finished 与 kill 兜底两个异步回调共享一次性闸门。
    auto restartScheduled = std::make_shared<bool>(false);
    m_restartScheduled = restartScheduled;
    QObject::connect(process.data(), &QProcess::finished, this,
                     [this, process, restartScheduled](int, QProcess::ExitStatus) {
        onTerminatedFinished(process, restartScheduled);
    });
    // M-2：终止途中旧进程可能异步报 FailedToStart（Qt 对 FailedToStart 只发
    // errorOccurred、不发 finished）。错误信号不能被一并断开，否则控制器永远
    // 停在 Phase::Stopping，pending 配置再也起不来，只能重启应用。
    QObject::connect(process.data(), &QProcess::errorOccurred, this,
                     [this, process, restartScheduled](QProcess::ProcessError error) {
        if (!restartScheduled || *restartScheduled) {
            return;
        }
        if (error != QProcess::FailedToStart && error != QProcess::Crashed) {
            return;
        }
        *restartScheduled = true;
        clearStartTimeout();
        finalizeProcess(process);
        m_restartScheduled.reset();
        m_phase = Phase::Idle;
        startPendingConfig();
    });
    if (stateOf(process.data()) == QProcess::NotRunning) {
        // 已退出：finished 不会再到达，直接触发一次收口。
        onTerminatedFinished(process, restartScheduled);
        return;
    }
    // 先关闭 stdin 写端：助手的 StdinReader 收到 EOF 后自行 quit()，
    // 释放监听端口；若宽限期内仍未退出再 kill 兜底。
    if (process->state() != QProcess::NotRunning) {
        process->closeWriteChannel();
    }
    terminateOf(process.data());
    // 事件驱动兜底：宽限期后仍存活才 kill（Windows GUI 助手对 terminate 无响应）。
    const int graceMs = m_terminateGraceMs > 0 ? m_terminateGraceMs : kTerminateGraceMs;
    QTimer::singleShot(graceMs, this,
                       [this, process, restartScheduled]() {
        if (!process) {
            return;
        }
        if (stateOf(process.data()) == QProcess::NotRunning) {
            // M-2：进程已不在运行但 finished 没来（启动失败的异步路径），
            // 这里必须收口，否则 Stopping 没有出口。
            onTerminatedFinished(process, restartScheduled);
            return;
        }
        killOf(process.data());
        // Qt6 QProcess::kill() 返回 void，无法直接检查返回值；kill 是异步的
        // （Windows TerminateProcess 不保证立即退出），后续由 waitAfterKill
        // 轮询确认 state()==NotRunning 或等待 finished 信号。
        // 绝不能在这里立即 finalizeProcess——那会对仍在运行的 QProcess 调
        // deleteLater，~QProcess 隐式 kill()+waitForFinished(30000) 阻塞网络线程，
        // 且新进程可能在旧进程尚未释放端口时就启动。
        waitAfterKill(process, restartScheduled);
    });
}

void Controller::waitAfterKill(const QPointer<QProcess> &process,
                               const std::shared_ptr<bool> &restartScheduled)
{
    if (!restartScheduled || *restartScheduled) {
        // finished 信号已先一步收口，无需重复。
        return;
    }
    if (!process) {
        // 句柄已丢失：保持 Stopping，绝不启动新进程。
        return;
    }
    if (stateOf(process.data()) == QProcess::NotRunning) {
        // 确认退出后才收口：finished 信号路径已确认，kill 轮询在这里确认。
        onTerminatedFinished(process, restartScheduled, /*fromKillFallback=*/true);
        return;
    }
    // 每 20ms 轮询一次，最多 kKillWaitBudgetMs。M-04：预算耗尽绝不收口，
    // 因为此时进程仍存活——deleteLater 会触发 ~QProcess 隐式 30s 等待，
    // 且新助手会与占端口的旧进程冲突。保持 Stopping 与句柄，改低频轮询等待
    // finished 或 state() 变为 NotRunning。
    const int budget = m_killWaitBudgetMs > 0 ? m_killWaitBudgetMs : kKillWaitBudgetMs;
    const int elapsed = m_killWaitElapsed;
    if (elapsed >= budget) {
        if (!m_killWaitWarned) {
            m_killWaitWarned = true;
            m_lastError = QObject::tr("CDN 代理子进程未能退出，暂停重启以避免端口冲突");
            writeLog(m_lastError);
        }
        QTimer::singleShot(kKillPollExpiredMs, this,
                           [this, process, restartScheduled]() {
            waitAfterKill(process, restartScheduled);
        });
        return;
    }
    m_killWaitElapsed = elapsed + kKillPollMs;
    QTimer::singleShot(kKillPollMs, this, [this, process, restartScheduled]() {
        waitAfterKill(process, restartScheduled);
    });
}

void Controller::startPendingConfig()
{
    Q_ASSERT(m_process == nullptr);
    if (m_phase == Phase::Running) {
        return;
    }
    if (!m_pendingConfig) {
        m_phase = Phase::Idle;
        return;
    }
    // 被后续 apply/stop 取代（generation 已变）则丢弃这次待应用配置。
    if (!m_pendingGeneration.isCurrent(m_generation.value())) {
        m_pendingConfig.reset();
        m_phase = Phase::Idle;
        return;
    }
    const Config config = *m_pendingConfig;
    m_pendingConfig.reset();
    startProcess(config);
}

void Controller::stop()
{
    if (QThread::currentThread() != thread()) {
        writeLog(QObject::tr("停止 CDN 代理被跨线程调用，已拒绝"));
        return;
    }
    m_pendingConfig.reset();
    terminateProcess();
}

bool Controller::isRunning() const
{
    return stateOf(m_process.data()) != QProcess::NotRunning;
}

QString Controller::lastError() const
{
    return m_lastError;
}

void Controller::apply(const Config &config)
{
    if (QThread::currentThread() != thread()) {
        writeLog(QObject::tr("启动 CDN 代理被跨线程调用，已拒绝"));
        return;
    }
    if (!config.enabled) {
        // 关闭：撤销任何待应用配置，终止旧进程，不等它重启。
        m_pendingConfig.reset();
        terminateProcess();
        return;
    }

    // 配置变化不必重启子进程：子进程已在运行且端口不变时，通过 stdin 管道
    // 下发新的节点列表，助手热更新后回 READY 确认。重启只在端口变化或
    // 子进程不在时发生（端口变了要重新 listen，只能重启）。
    if (m_phase == Phase::Running && m_process != nullptr && config.port == m_childPort) {
        m_pendingConfig.reset();
        sendConfigToChild(config);
        return;
    }

    // P1-9：先把新配置挂起，再终止旧进程。startPendingConfig 会在旧进程
    // finished（或 kill 兜底）后才真正启动，避免 Windows 下旧助手未退、端口被占。
    m_pendingConfig = config;
    m_pendingGeneration.set(m_generation.value() + 1); // terminateProcess 会作废当前代次
    terminateProcess();
}

void Controller::sendConfigToChild(const Config &config)
{
    QProcess *process = m_process.data();
    if (process == nullptr) {
        return;
    }
    QByteArray command = "SET " + QByteArray::number(config.port);
    for (const QString &address : config.addresses) {
        command += ' ' + address.toLatin1();
    }
    command += '\n';
    if (m_configSender) {
        m_configSender(process, command);
        return;
    }
    process->write(command);
}

void Controller::startProcess(const Config &config)
{
    m_lastError.clear();
    const QString program = programPath();
    if (!QFileInfo::exists(program)) {
        m_lastError = QObject::tr("找不到 CDN 代理子进程：%1").arg(program);
        writeLog(m_lastError);
        // M-7：助手不存在等于启动失败，报告给观察者。
        notifyState(false, m_lastError);
        m_phase = Phase::Idle;
        return;
    }

    m_generation.invalidate();
    const std::uint64_t generation = m_generation.value();
    // R2-P1-06：生产 QProcess 绝不挂 Controller 为父对象。挂父对象时，~Controller
    // 经 ~QObject 同步删除仍在运行的子 QProcess，Qt 内部执行 kill()+waitForFinished(30000)，
    // 在网络线程阻塞 30s（违反"绝不 waitFor*"契约）。生命周期完全由 finished/kill
    // 状态机 + finalizeProcess 的 deleteLater 管理。测试注入的 fake 仍可用 parent 持有。
    QProcess *process = m_processFactory ? m_processFactory(this) : new QProcess();
    process->setProcessChannelMode(QProcess::MergedChannels);
    // QPointer 捕获：进程被回收后回调里判空，绝不碰悬空指针。
    QPointer<QProcess> weak = process;
    m_process = weak;
    m_phase = Phase::Running;
    // 按值冻结本轮参数，供各异步回调捕获（apply 返回后 config 已失效）。
    const quint16 startedPort = config.port;
    m_childPort = startedPort;  // 热更新配置时用它判断是否需要重启（端口变了才重启）
    const int addressCount = config.addresses.size();
    m_stdoutBuffer.clear();

    QObject::connect(process, &QProcess::errorOccurred, this,
                     [this, weak, generation](QProcess::ProcessError error) {
        if (!m_generation.isCurrent(generation) || weak != m_process) {
            return;
        }
        if (error == QProcess::Crashed || error == QProcess::FailedToStart) {
            m_lastError = QObject::tr("CDN 代理子进程异常（错误码 %1）").arg(int(error));
            m_runtime.setState(false, m_runtime.port());
            writeLog(m_lastError);
            // M-7：启动失败/崩溃是 StartFailed 事实。
            notifyState(false, m_lastError);
            // FailedToStart 时进程根本没起来，finished 可能不来：统一回收局部 process。
            clearStartTimeout();
            finalizeProcess(weak);
            m_phase = Phase::Idle;
            startPendingConfig();
        }
    });
    QObject::connect(process, &QProcess::finished, this,
                     [this, weak, generation](int, QProcess::ExitStatus) {
        onProcessFinished(weak.data(), generation);
    });
    QObject::connect(process, &QProcess::readyReadStandardOutput, this,
                     [this, weak, generation, startedPort]() {
        if (!m_generation.isCurrent(generation) || weak != m_process || !weak) {
            return;
        }
        // R2-P1-07：先按行解析助手的就绪握手；只有匹配本轮端口的 READY 才
        // 置 enabled。其余输出照常写日志。分行缓冲，处理 stdout 分片。
        const QByteArray chunk = m_stdoutReader
            ? m_stdoutReader(weak.data(), startedPort)
            : weak->readAllStandardOutput();
        m_stdoutBuffer.append(chunk);
        int newline = m_stdoutBuffer.indexOf('\n');
        while (newline >= 0) {
            const QByteArray line = m_stdoutBuffer.left(newline).trimmed();
            m_stdoutBuffer.remove(0, newline + 1);
            const QByteArray token(net::cdn::kReadyToken);
            if (line.startsWith(token) && line.mid(token.size()).trimmed()
                    == QByteArray::number(startedPort)) {
                m_runtime.setState(true, startedPort);
                m_lastError.clear();
                writeLog(QObject::tr("CDN 代理已就绪：127.0.0.1:%1").arg(startedPort));
                // M-7：READY 是 Applied 终态（含热更新 SET 后的再次确认）。
                notifyState(true, QString());
                clearStartTimeout();
            } else if (!line.isEmpty()) {
                writeLog(QObject::tr("CDN 代理：%1")
                             .arg(QString::fromUtf8(line)));
            }
            newline = m_stdoutBuffer.indexOf('\n');
        }
    });
    // R2-P1-07：started 只表示子进程被创建，不代表助手已 listen。这里不再
    // 置 enabled——真正的就绪由上面的 stdout READY 握手确认。
    // L-8：统一超时契约——从 start() 起 3s 总预算，started 不重置也不撤销；
    // 只有 READY 握手到达才撤销超时（慢启动环境不会被 started 意外续命）。
    QObject::connect(process, &QProcess::started, this,
                     [this, weak, generation, startedPort, addressCount]() {
        if (!m_generation.isCurrent(generation) || weak != m_process) {
            return;
        }
        writeLog(QObject::tr("CDN 代理进程已启动，等待就绪握手：127.0.0.1:%1，节点 %2 个")
                     .arg(startedPort).arg(addressCount));
    });

    QStringList args;
    args << QLatin1String("--port") << QString::number(config.port);
    args.append(config.addresses);
    scheduleStartTimeout(process, generation);
    if (m_processStarter) {
        m_processStarter(process, program, args);
    } else {
        process->start(program, args);
    }
    // 注意：这里不 waitForStarted。runtime 等助手的 stdout READY 握手到达才
    // 置 true（R2-P1-07），确保 listen 真正完成后 QNAM 才把域名导向本地代理；
    // 握手超时走 terminateProcess，QNAM 期间保持直连，不会连到未监听的端口。
}

} // namespace net::cdn
