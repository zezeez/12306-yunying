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

namespace net::cdn {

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
}

Controller::~Controller()
{
    terminateProcess();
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

void Controller::terminateProcess()
{
    QProcess *process = m_process;
    m_process = nullptr;
    m_runtime.setState(false, m_runtime.port());
    if (process == nullptr) {
        return;
    }
    if (process->state() != QProcess::NotRunning) {
        process->terminate();
        if (!process->waitForFinished(1500)) {
            process->kill();
            process->waitForFinished(1000);
        }
    }
    process->deleteLater();
}

void Controller::stop()
{
    if (QThread::currentThread() != thread()) {
        writeLog(QObject::tr("停止 CDN 代理被跨线程调用，已拒绝"));
        return;
    }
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
        terminateProcess();
        return;
    }

    terminateProcess();
    m_lastError.clear();
    const QString program = programPath();
    if (!QFileInfo::exists(program)) {
        m_lastError = QObject::tr("找不到 CDN 代理子进程：%1").arg(program);
        writeLog(m_lastError);
        return;
    }

    QProcess *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::Crashed || error == QProcess::FailedToStart) {
            m_lastError = QObject::tr("CDN 代理子进程异常（错误码 %1）").arg(int(error));
            m_runtime.setState(false, m_runtime.port());
            writeLog(m_lastError);
        }
    });
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (status != QProcess::NormalExit || code != 0) {
            m_lastError = QObject::tr("CDN 代理子进程退出：code=%1 status=%2").arg(code).arg(int(status));
        }
        m_runtime.setState(false, m_runtime.port());
        writeLog(m_lastError);
    });
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process]() {
        const QString text = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
        writeLog(QObject::tr("CDN 代理：%1").arg(text));
    });

    QStringList args;
    args << QLatin1String("--port") << QString::number(config.port);
    args.append(config.addresses);
    process->start(program, args);
    if (!process->waitForStarted(3000)) {
        m_lastError = QObject::tr("CDN 代理子进程启动超时：%1").arg(program);
        terminateProcess();
        writeLog(m_lastError);
        return;
    }

    m_process = process;
    m_runtime.setState(true, config.port);
    m_lastError.clear();
    writeLog(QObject::tr("CDN 代理已启动：127.0.0.1:%1，节点 %2 个")
                 .arg(config.port).arg(config.addresses.size()));
}

} // namespace net::cdn
