#include "net/cdn/connectproxy.h"
#include "net/cdn/cdnproxy.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>

#include <cstdio>
#include <functional>

#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

// 读取父进程通过管道（stdin）下发的配置行。阻塞读放在独立线程里：
// Windows 上 stdin 不是 socket，不能用 QSocketNotifier。
// EOF（父进程消失或主动关闭管道）时回调 onEof：助手据此退出，
// 避免主程序崩溃/被杀后残留进程继续占着代理端口。
class StdinReader : public QThread
{
public:
    using CommandHandler = std::function<void(const QString &)>;
    using EofHandler = std::function<void()>;

    StdinReader(CommandHandler onCommand, EofHandler onEof, QObject *parent = nullptr)
        : QThread(parent), m_onCommand(std::move(onCommand)), m_onEof(std::move(onEof))
    {
    }

protected:
    void run() override
    {
        QByteArray buffer;
        char chunk[1024];
        while (true) {
            const int n = readStdin(chunk, static_cast<int>(sizeof(chunk)));
            if (n <= 0) {
                if (m_onEof) {
                    m_onEof();
                }
                return;
            }
            buffer.append(chunk, n);
            int newline = buffer.indexOf('\n');
            while (newline >= 0) {
                const QByteArray line = buffer.left(newline).trimmed();
                buffer.remove(0, newline + 1);
                if (!line.isEmpty() && m_onCommand) {
                    m_onCommand(QString::fromLatin1(line));
                }
                newline = buffer.indexOf('\n');
            }
        }
    }

private:
    static int readStdin(char *buffer, int size)
    {
#ifdef Q_OS_WIN
        return _read(0, buffer, size);
#else
        const ssize_t n = ::read(0, buffer, static_cast<size_t>(size));
        return n > 0 ? static_cast<int>(n) : 0;
#endif
    }

    CommandHandler m_onCommand;
    EofHandler m_onEof;
};

// 解析 "SET <port|-> <addr1> <addr2> ..."：
// port 为 "-" 表示沿用当前监听端口；地址列表为空视为无变更。
bool parseSetCommand(const QString &line, quint16 *port, QStringList *addresses)
{
    const QStringList parts = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.first() != QLatin1String("SET")) {
        return false;
    }
    if (parts.size() < 2) {
        return false;
    }
    const QString portText = parts.at(1);
    if (portText == QLatin1String("-")) {
        *port = 0;  // 沿用当前端口
    } else {
        bool ok = false;
        const int parsed = portText.toInt(&ok);
        if (!ok || parsed < 1 || parsed > 65535) {
            return false;
        }
        *port = static_cast<quint16>(parsed);
    }
    *addresses = parts.mid(2);
    return true;
}

} // namespace

// 本地 CONNECT 代理助手：转发逻辑在 net::cdn::ConnectProxy（与单测共用），
// 这里只负责解析参数、监听、输出就绪握手，并接收父进程管道下发的配置变更。
int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    quint16 port = net::cdn::kDefaultProxyPort;
    QStringList addresses;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--port") && i + 1 < argc) {
            bool ok = false;
            const int parsed = QString::fromLocal8Bit(argv[++i]).toInt(&ok);
            if (ok && parsed >= 1 && parsed <= 65535) {
                port = static_cast<quint16>(parsed);
            }
            continue;
        }
        QHostAddress address;
        // L-3：拒绝未指定地址（0.0.0.0 / ::），否则连 0.0.0.0:443 等价本机回环。
        if (address.setAddress(arg) && !address.isNull() && !address.isLoopback()
            && !address.isMulticast() && !address.isBroadcast()
            && address != QHostAddress::AnyIPv4 && address != QHostAddress::AnyIPv6) {
            addresses.append(address.toString());
        }
    }
    if (addresses.isEmpty()) {
        std::printf("cdnproxy: no usable IP address supplied\n");
        return 2;
    }

    net::cdn::ConnectProxy proxy;
    QObject::connect(&proxy, &net::cdn::ConnectProxy::listenFailed,
                     [](const QString &error) {
                         std::printf("cdnproxy: listen failed: %s\n", qPrintable(error));
                         std::fflush(stdout);
                     });
    if (!proxy.start(port, addresses)) {
        return 3;
    }
    // R2-P1-07：listen 真正成功后才输出就绪握手。Controller 解析到它才
    // 把 runtime 置 enabled，避免 started 早于 listen 时连接被拒。
    std::printf("%s %u\n", net::cdn::kReadyToken, static_cast<unsigned>(proxy.serverPort()));
    std::fflush(stdout);

    // 父进程管道下发配置：SET <port|-> <addr...>
    // 配置变化不再重启子进程——热更新地址列表，端口变化时重新监听。
    net::cdn::ConnectProxy *proxyPtr = &proxy;
    StdinReader reader(
        [proxyPtr](const QString &line) {
            QMetaObject::invokeMethod(
                proxyPtr,
                [proxyPtr, line]() {
                    quint16 newPort = 0;
                    QStringList newAddresses;
                    if (!parseSetCommand(line, &newPort, &newAddresses)
                        || newAddresses.isEmpty()) {
                        std::printf("cdnproxy: bad config command: %s\n",
                                    qPrintable(line));
                        std::fflush(stdout);
                        return;
                    }
                    const quint16 actual = proxyPtr->applyConfig(
                        newPort != 0 ? newPort : proxyPtr->serverPort(), newAddresses);
                    if (actual == 0) {
                        return;  // 监听失败：listenFailed 已输出诊断
                    }
                    std::printf("%s %u\n", net::cdn::kReadyToken,
                                static_cast<unsigned>(actual));
                    std::fflush(stdout);
                },
                Qt::QueuedConnection);
        },
        []() {
            // 父进程消失（管道 EOF）：自行退出，释放代理端口。
            QMetaObject::invokeMethod(
                qApp,
                []() {
                    qApp->quit();
                },
                Qt::QueuedConnection);
        });
    reader.start();

    const int exitCode = app.exec();
    // 关闭 stdin 让阻塞在 readStdin 的线程立即得到 EOF 退出，再 wait() 回收，
    // 避免 qApp->quit() 先于线程函数返回就析构 QThread 的竞态。
#ifdef Q_OS_WIN
    _close(0);
#else
    ::close(0);
#endif
    reader.wait();
    return exitCode;
}
