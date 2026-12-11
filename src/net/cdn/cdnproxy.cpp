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
constexpr int kTerminateGraceMs = 1500;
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
        if (!address.setAddress(line) || address.isNull() || address.isLoopback()
            || address.isMulticast() || address.isBroadcast()) {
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
    // 析构仍在网络线程：只 terminate + disconnect，绝不 waitFor*。
    // socket/进程都以本对象为父，Qt 父树会在事件循环收尾时回收。
    ++m_generation;
    clearStartTimeout();
    if (QProcess *process = m_process.data()) {
        QObject::disconnect(process, nullptr, nullptr, nullptr);
        if (process->state() != QProcess::NotRunning) {
            process->terminate();
        }
        process->deleteLater();
        m_process = nullptr;
    }
    m_runtime.setState(false, m_runtime.port());
}

void Controller::writeLog(const QString &message) const
{
    if (m_log != nullptr && !message.isEmpty()) {
        m_log->post(message);
    }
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
        if (generation != m_generation || process != m_process) {
            return;
        }
        m_lastError = QObject::tr("CDN 代理子进程启动超时：%1").arg(programPath());
        writeLog(m_lastError);
        // 超时仍走事件驱动终止：不 waitForFinished。
        terminateProcess();
    });
    m_startTimer->start(m_startTimeoutMs > 0 ? m_startTimeoutMs : kStartTimeoutMs);
}

void Controller::onProcessFinished(QProcess *process, int generation)
{
    // 报告点名的缺陷：旧进程晚退时不得改写新代理的 runtime。
    if (generation != m_generation || process != m_process) {
        return;
    }
    clearStartTimeout();
    if (process->exitStatus() != QProcess::NormalExit || process->exitCode() != 0) {
        m_lastError = QObject::tr("CDN 代理子进程退出：code=%1 status=%2")
                          .arg(process->exitCode()).arg(int(process->exitStatus()));
    }
    m_runtime.setState(false, m_runtime.port());
    writeLog(m_lastError);
    m_process = nullptr;
    process->deleteLater();
}

void Controller::terminateProcess()
{
    ++m_generation;
    clearStartTimeout();
    QPointer<QProcess> process = m_process;
    m_process = nullptr;
    m_runtime.setState(false, m_runtime.port());
    if (!process) {
        // 没有旧进程：待应用配置可立即启动（无需等 finished）。
        startPendingConfig();
        return;
    }
    const int termGeneration = m_generation;
    // 先断开旧回调：终止途中的 error/finished 不再改写共享状态。
    QObject::disconnect(process.data(), nullptr, nullptr, nullptr);
    // P1-9：挂一个一次性 finished 回调——旧进程真正退出后才启动新配置。
    // 这是"停旧→启新"的事件驱动衔接点；FakeProcess 也会发 finished，测试可覆盖。
    // 用 shared_ptr 而非栈引用：三个回调异步执行，栈变量会悬空。
    auto restartScheduled = std::make_shared<bool>(false);
    QObject::connect(process.data(), &QProcess::finished, this,
                     [this, termGeneration, restartScheduled](int, QProcess::ExitStatus) {
        if (termGeneration != m_generation || *restartScheduled) {
            return;
        }
        *restartScheduled = true;
        startPendingConfig();
    });
    if (process->state() == QProcess::NotRunning) {
        // 已退出：finished 不会再到达，直接触发一次待应用配置。
        *restartScheduled = true;
        startPendingConfig();
        process->deleteLater();
        return;
    }
    process->terminate();
    // 事件驱动兜底：宽限期后仍存活才 kill（Windows GUI 助手对 terminate 无响应）；
    // kill 后 finished 会到达并触发待应用配置；若 fake 不发 finished，这里补一次。
    QTimer::singleShot(kTerminateGraceMs, this,
                       [this, process, termGeneration, restartScheduled]() {
        if (!process || process->state() == QProcess::NotRunning) {
            return;
        }
        process->kill();
        if (!*restartScheduled && termGeneration == m_generation) {
            *restartScheduled = true;
            // kill 可能异步才发 finished，再给一拍让端口释放后启动新配置。
            QTimer::singleShot(50, this, [this]() { startPendingConfig(); });
        }
    });
}

void Controller::startPendingConfig()
{
    if (!m_pendingConfig) {
        return;
    }
    const Config config = *m_pendingConfig;
    m_pendingConfig.reset();
    // 被后续 apply/stop 取代（generation 已变）则丢弃这次待应用配置。
    if (m_pendingGeneration != m_generation) {
        return;
    }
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
    return m_process != nullptr && m_process->state() != QProcess::NotRunning;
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

    // P1-9：先把新配置挂起，再终止旧进程。startPendingConfig 会在旧进程
    // finished（或 kill 兜底）后才真正启动，避免 Windows 下旧助手未退、端口被占。
    m_pendingConfig = config;
    m_pendingGeneration = m_generation + 1; // terminateProcess 会 ++m_generation
    terminateProcess();
}

void Controller::startProcess(const Config &config)
{
    m_lastError.clear();
    const QString program = programPath();
    if (!QFileInfo::exists(program)) {
        m_lastError = QObject::tr("找不到 CDN 代理子进程：%1").arg(program);
        writeLog(m_lastError);
        return;
    }

    ++m_generation;
    const int generation = m_generation;
    QProcess *process = m_processFactory ? m_processFactory(this) : new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    // QPointer 捕获：进程被回收后回调里判空，绝不碰悬空指针。
    QPointer<QProcess> weak = process;
    m_process = weak;

    QObject::connect(process, &QProcess::errorOccurred, this,
                     [this, weak, generation](QProcess::ProcessError error) {
        if (generation != m_generation || weak != m_process) {
            return;
        }
        if (error == QProcess::Crashed || error == QProcess::FailedToStart) {
            m_lastError = QObject::tr("CDN 代理子进程异常（错误码 %1）").arg(int(error));
            m_runtime.setState(false, m_runtime.port());
            writeLog(m_lastError);
            // FailedToStart 时进程根本没起来，finished 可能不来：显式回收局部 process。
            clearStartTimeout();
            if (weak) {
                QObject::disconnect(weak.data(), nullptr, nullptr, nullptr);
                weak->deleteLater();
            }
            m_process = nullptr;
        }
    });
    QObject::connect(process, &QProcess::finished, this,
                     [this, weak, generation](int, QProcess::ExitStatus) {
        onProcessFinished(weak.data(), generation);
    });
    QObject::connect(process, &QProcess::readyReadStandardOutput, this,
                     [this, weak, generation]() {
        if (generation != m_generation || weak != m_process || !weak) {
            return;
        }
        const QString text = QString::fromUtf8(weak->readAllStandardOutput()).trimmed();
        writeLog(QObject::tr("CDN 代理：%1").arg(text));
    });
    // started 到达即撤销启动超时；代次不符说明本轮已被新配置取代。
    // 按值捕获 port/节点数，避免 apply 返回后引用失效。
    const quint16 startedPort = config.port;
    const int addressCount = config.addresses.size();
    QObject::connect(process, &QProcess::started, this,
                     [this, weak, generation, startedPort, addressCount]() {
        if (generation != m_generation || weak != m_process) {
            return;
        }
        clearStartTimeout();
        m_runtime.setState(true, startedPort);
        m_lastError.clear();
        writeLog(QObject::tr("CDN 代理已启动：127.0.0.1:%1，节点 %2 个")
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
    // 注意：这里不 waitForStarted。runtime 等 started 信号到达才置 true；
    // 探测结束后若进程还没起来，QNAM 保持直连，不会连到尚未监听的端口。
}

} // namespace net::cdn
