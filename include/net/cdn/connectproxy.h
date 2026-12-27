#ifndef NET_CDN_CONNECTPROXY_H
#define NET_CDN_CONNECTPROXY_H

#include <QObject>
#include <QString>
#include <QStringList>

namespace net::cdn {

// 本地 CONNECT 代理的转发核心：助手进程（cdnproxy）与单测共用同一份实现。
//
// 只做透明隧道：不解密、不缓存、不改 Host/SNI。命中目标域名后按用户提供的
// IP 顺序轮换，某个 IP 连不上就试下一个。
//
// 关闭语义（H-1）：对端正常关闭（FIN）不是错误。QTcpSocket 在 FIN 到达时先发
// errorOccurred(RemoteHostClosedError)，再发 disconnected；旧实现一律当错误
// cleanup() → abort()，会丢弃写缓冲里尚未发出的数据，导致最后一个响应块被截断
// （TCP 半关闭也完全不支持）。现在两端统一走 disconnectFromHost()：先把写缓冲
// 排空再半关闭，只有真实错误才 abort()。
class ConnectProxy : public QObject
{
    Q_OBJECT
public:
    explicit ConnectProxy(QObject *parent = nullptr);
    ~ConnectProxy() override;

    // 监听 127.0.0.1:port 并服务 CONNECT 隧道；成功返回 true。
    // addresses 是候选节点 IP（按顺序轮换）；targetPort 是上游端口，
    // 生产固定为 443，单测用假上游端口。
    bool start(quint16 port, const QStringList &addresses, quint16 targetPort = 0);
    // 热更新配置（父进程通过管道下发，配置变化不必重启子进程）：
    // 更新候选节点；端口变化时重新监听。返回当前实际监听端口，
    // 0 表示重新监听失败（错误经 listenFailed 报出）。
    quint16 applyConfig(quint16 port, const QStringList &addresses);
    void stop();
    quint16 serverPort() const;

signals:
    // listen 失败原因：助手据此打印诊断并以非零码退出。
    void listenFailed(const QString &error);

private:
    class Impl;
    Impl *d = nullptr;
};

} // namespace net::cdn

#endif // NET_CDN_CONNECTPROXY_H
