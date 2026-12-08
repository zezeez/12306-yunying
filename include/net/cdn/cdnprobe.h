#ifndef NET_CDN_CDNPROBE_H
#define NET_CDN_CDNPROBE_H

#include <QList>
#include <QObject>
#include <QStringList>

#include <functional>

namespace core {
class LogBus;
}

namespace net::cdn {

// 单次探测超时：沿用历史 CDN 实现的 3 秒。TLS 握手在超时内完成才算节点可用。
inline constexpr int kProbeTimeoutMs = 3000;

// 节点可用性探测。历史上 Cdn::startTest() 用 QSslSocket 连 IP:443，
// 把 peerVerifyName 设为 kyfw.12306.cn，只有 encrypted() 到达才算可用；
// sslErrors / 连接错误 / 3 秒超时都淘汰。这里保留同一语义，但并发探测并把
// 结果回调给调用方，避免串行 64 个节点阻塞网络线程。
//
// 注入 probe 只用于测试注入确定性结果；生产走 TLS 握手实现。
class Prober : public QObject
{
    Q_OBJECT
public:
    using Result = std::function<void(const QStringList &available)>;
    using Probe = std::function<void(const QString &address, int timeoutMs,
                                     const std::function<void(bool)> &done)>;

    explicit Prober(core::LogBus *log = nullptr, Probe probe = {}, int timeoutMs = kProbeTimeoutMs,
                    QObject *parent = nullptr);

    // 探测完成后回调可用地址（按输入顺序），未通过的地址不会出现在结果里。
    // 重复调用会先取消上一轮：上一轮的回调不会触发。
    void start(const QStringList &addresses, Result done);

    // 取消当前探测：已发出的回调被忽略，不会调用 done。
    void cancel();

private:
    struct Attempt
    {
        QString address;
        bool pending = true;
        bool available = false;
    };

    static void probeTls(const QString &address, int timeoutMs,
                         const std::function<void(bool)> &done);
    void finalize(int generation);
    void writeLog(const QString &message) const;

    core::LogBus *m_log = nullptr;
    Probe m_probe;
    int m_timeoutMs = kProbeTimeoutMs;
    int m_generation = 0;
    QList<Attempt> m_attempts;
    Result m_done;
};

} // namespace net::cdn

#endif // NET_CDN_CDNPROBE_H
