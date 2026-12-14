#ifndef NET_STUN_STUNCLIENT_H
#define NET_STUN_STUNCLIENT_H

#include "core/log/log_bus.h"
#include "net/stun/stunprotocol.h"
#include "net/stun/stunservers.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QHostInfo>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <utility>

class QTimer;
class QUdpSocket;

namespace net {

// 公网映射地址查询：向 STUN 服务器发 Binding Request，回包里的
// XOR-MAPPED-ADDRESS 就是本机的公网 IP:端口。支付域只需要 IP 文本。
//
// 这是异步组件：fetch() 立即返回，结果经回调送回调用方的线程（网络线程）。
// 与 PayClient 一样只在网络线程使用——socket 与定时器在本对象所属线程创建，
// 命令入口带线程守卫。NetworkStack 在网络线程构造并注入，shutdown() 里销毁。
//
// 默认按 stun::defaultServers() 的顺序做故障转移：Google 四台优先，
// stun.miwifi.com 兜底。每台服务器会把 DNS 返回的地址都试一遍（小米有两个
// A 记录且有丢包），全部失败才回调空串，由调用方决定如何降级（支付场景是
// "IP 取不到也继续收银台"），不在本类里塞业务策略。
//
// 整个 fetch 有 4 秒总预算，避免某台服务器连续超时把支付流程拖住。
class StunClient : public QObject
{
    Q_OBJECT
public:
    using FetchCallback = std::function<void(const QString &ip)>;
    using ServerList = QList<stun::ServerSpec>;

    // 默认走公共服务器清单；单测可注入自定义清单（含本地假服务器）。
    explicit StunClient(core::LogBus &log, QObject *parent = nullptr,
                        ServerList servers = stun::defaultServers());
    // 便捷构造：只查一台服务器，兼容既有单测与调用点。
    StunClient(core::LogBus &log, QObject *parent, QString serverHost, quint16 serverPort);
    ~StunClient() override;

    StunClient(const StunClient &) = delete;
    StunClient &operator=(const StunClient &) = delete;

    // 异步查询公网 IP。回调保证恰好触发一次（除非 abort() 后不再触发）。
    // 必须在网络线程调用：跨线程调用会被守卫拒绝并记日志。
    void fetch(FetchCallback callback);

    // 取消在途查询：断开 socket、停定时器，回调不再触发。供 shutdown() 使用，
    // 避免"对象已析构但迟到回包仍回调"的悬垂。必须在网络线程调用。
    void abort();

    // 单测辅助：当前是否有在途请求。
    bool isPending() const { return m_pending; }

private slots:
    void onReadyRead();
    void onTimeout();

private:
    bool requireNetworkThread(const char *entry) const;
    void startServer();
    void onResolved(const QHostInfo &info);
    void startAddress();
    bool startQuery(const QHostAddress &server);
    void nextAddress();
    void finish(const QString &ip);
    void closeSocket();

    core::LogBus &m_log;
    const ServerList m_servers;
    int m_serverIndex = 0;
    QList<QHostAddress> m_addresses; // 当前服务器 DNS 解析出的地址（IPv4 优先）
    int m_addressIndex = 0;
    QUdpSocket *m_socket = nullptr;
    QTimer *m_timer = nullptr;
    QByteArray m_txid;
    QHostAddress m_serverAddress; // 当前尝试的地址，用于回包来源校验
    quint16 m_serverPort = 0;
    QElapsedTimer m_budget; // 单次 fetch 的总预算计时
    FetchCallback m_callback;
    bool m_pending = false;
    int m_attempt = 0; // 当前地址已尝试次数（0 起）
    // 每个 fetch 分配一个请求序号，迟到的旧回包/定时器/DNS 回调不得触发新请求。
    quint64 m_generation = 0;
};

} // namespace net

#endif // NET_STUN_STUNCLIENT_H
