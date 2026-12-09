#include "net/cdn/cdnprobe.h"

#include "core/log/log_bus.h"
#include "net/cdn/cdnproxy.h"

#include <QHostAddress>
#include <QPointer>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslSocket>
#include <QTimer>

#include <memory>

namespace net::cdn {

Prober::Prober(core::LogBus *log, Probe probe, int timeoutMs, QObject *parent)
    : QObject(parent)
    , m_log(log)
    , m_probe(std::move(probe))
    , m_timeoutMs(timeoutMs > 0 ? timeoutMs : kProbeTimeoutMs)
{
}

void Prober::writeLog(const QString &message) const
{
    if (m_log != nullptr && !message.isEmpty()) {
        m_log->post(message);
    }
}

Prober::~Prober()
{
    // 析构前先切断在途 socket 的回调链：socket 以本对象为父，即便事件循环
    // 还没真正停下，也不会有事后的 finish 去碰已释放的成员。
    abortInFlight();
}

void Prober::abortInFlight()
{
    // 先清空容器并逐个断开：disconnect 保证后续到达的 socket 事件不再触发
    // finish / doneOne；abort + deleteLater 回收底层连接。
    const QList<QPointer<QSslSocket>> sockets = m_sockets;
    m_sockets.clear();
    for (const QPointer<QSslSocket> &weak : sockets) {
        if (QSslSocket *socket = weak.data()) {
            QObject::disconnect(socket, nullptr, nullptr, nullptr);
            socket->abort();
            socket->deleteLater();
        }
    }
}

void Prober::probeTls(const QString &address, int timeoutMs,
                      const std::function<void(bool)> &done)
{
    // socket 挂到 Prober 父树：本对象析构时 Qt 会连带回收所有在途 socket，
    // 不会出现“Prober 已死、socket 仍在网络线程派发事件”的窗口。
    auto *socket = new QSslSocket(this);
    m_sockets.append(socket);
    auto *timer = new QTimer(socket);
    timer->setSingleShot(true);
    auto once = std::make_shared<bool>(false);
    // 回调不裸捕获 this：self 为空即说明 Prober 已析构，直接返回。
    const QPointer<Prober> self(this);
    const auto finish = [self, socket, timer, done, once](bool available) {
        if (*once) {
            return;
        }
        *once = true;
        timer->stop();
        QObject::disconnect(socket, nullptr, nullptr, nullptr);
        socket->abort();
        // 从在途列表摘除（QPointer 失效即表示已被 cancel/析构回收）。
        if (self) {
            self->m_sockets.removeAll(socket);
        }
        socket->deleteLater();
        done(available);
    };

    // 系统 CA 枚举只做一次：64 个节点并发探测时不重复读证书库。
    static const QList<QSslCertificate> systemCa = QSslConfiguration::systemCaCertificates();
    QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
    ssl.setCaCertificates(systemCa);
    socket->setSslConfiguration(ssl);
    socket->setPeerVerifyMode(QSslSocket::VerifyPeer);
    socket->setPeerVerifyName(QLatin1String(kTargetHost));

    QObject::connect(socket, &QSslSocket::encrypted, socket, [finish]() { finish(true); });
    QObject::connect(socket, &QSslSocket::errorOccurred, socket, [finish]() { finish(false); });
    QObject::connect(socket, QOverload<const QList<QSslError> &>::of(&QSslSocket::sslErrors),
                     socket, [finish]() { finish(false); });
    QObject::connect(timer, &QTimer::timeout, socket, [finish]() { finish(false); });

    // 第三个参数让 SNI 使用域名而不是 IP；peerVerifyName 同时保证证书按域名校验。
    socket->connectToHostEncrypted(address, kTargetPort, QLatin1String(kTargetHost));
    timer->start(timeoutMs);
}

void Prober::start(const QStringList &addresses, Result done)
{
    cancel();
    const int generation = m_generation;
    m_done = std::move(done);
    if (addresses.isEmpty()) {
        const QPointer<Prober> self(this);
        QMetaObject::invokeMethod(this, [self, generation]() {
            if (self) {
                self->finalize(generation);
            }
        }, Qt::QueuedConnection);
        return;
    }

    for (const QString &address : addresses) {
        m_attempts.append(Attempt{address, true, false});
    }

    // 先把所有槽位建好再发探测：注入的 probe 可能同步回调。
    // doneOne 捕获 QPointer：cancel/析构后即使注入的 probe 迟到回调，
    // self 为空即返回，不会再解引用已释放的 this。
    const QPointer<Prober> self(this);
    for (int i = 0; i < m_attempts.size(); ++i) {
        const QString address = m_attempts.at(i).address;
        const auto doneOne = [self, i, generation](bool available) {
            if (!self || generation != self->m_generation || i >= self->m_attempts.size()) {
                return;
            }
            Attempt &attempt = self->m_attempts[i];
            if (!attempt.pending) {
                return;
            }
            attempt.pending = false;
            attempt.available = available;
            bool allDone = true;
            for (const Attempt &item : self->m_attempts) {
                if (item.pending) {
                    allDone = false;
                    break;
                }
            }
            if (allDone && self) {
                // 延迟到本轮 start 的循环结束再收尾，避免同步回调清空 m_attempts。
                // context 用 self 存活对象：Prober 析构后这个 queued finalize 根本不会执行。
                QMetaObject::invokeMethod(self.data(), [self, generation]() {
                    if (self) {
                        self->finalize(generation);
                    }
                }, Qt::QueuedConnection);
            }
        };
        if (m_probe) {
            m_probe(address, m_timeoutMs, doneOne);
        } else {
            probeTls(address, m_timeoutMs, doneOne);
        }
    }
}

void Prober::cancel()
{
    ++m_generation;
    m_attempts.clear();
    m_done = {};
    // 关键：只递增代次不足以撤销在途 TLS socket——它们的 timeout/error
    // 事件仍会派发。必须主动 disconnect + abort + deleteLater，否则回调链
    // 在对象析构后仍可能触发（这正是 A4 门禁此前覆盖不到的那一层）。
    abortInFlight();
}

void Prober::finalize(int generation)
{
    if (generation != m_generation || !m_done) {
        return;
    }
    Result done = std::move(m_done);
    m_done = {};

    QStringList available;
    QStringList rejected;
    for (const Attempt &attempt : m_attempts) {
        if (attempt.available) {
            available.append(attempt.address);
        } else {
            rejected.append(attempt.address);
        }
    }
    m_attempts.clear();

    QString message = QObject::tr("CDN 可用性测试完成：%1/%2 个节点可用（每个节点最长 %3 ms）")
                          .arg(available.size()).arg(available.size() + rejected.size())
                          .arg(m_timeoutMs);
    if (!rejected.isEmpty()) {
        const QString sample = QStringList(rejected.mid(0, 8)).join(QLatin1String(", "));
        message += QObject::tr("；不可用：%1").arg(sample);
        if (rejected.size() > 8) {
            message += QObject::tr(" 等 %1 个").arg(rejected.size());
        }
    }
    writeLog(message);

    done(available);
}

} // namespace net::cdn
