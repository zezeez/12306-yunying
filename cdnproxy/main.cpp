#include "net/cdn/connectproxy.h"
#include "net/cdn/cdnproxy.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QStringList>

#include <cstdio>

// 本地 CONNECT 代理助手：转发逻辑在 net::cdn::ConnectProxy（与单测共用），
// 这里只负责解析参数、监听并输出就绪握手。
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
        if (address.setAddress(arg) && !address.isNull() && !address.isLoopback()
            && !address.isMulticast() && !address.isBroadcast()) {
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
    return app.exec();
}
