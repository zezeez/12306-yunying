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

void Prober::probeTls(const QString &address, int timeoutMs,
                      const std::function<void(bool)> &done)
{
    // socket 由 timer 的父对象管理；两路回调都可能先到，用 once 保证只报一次。
    auto *socket = new QSslSocket;
    auto *timer = new QTimer(socket);
    timer->setSingleShot(true);
    auto once = std::make_shared<bool>(false);
    const auto finish = [socket, timer, done, once](bool available) {
        if (*once) {
            return;
        }
        *once = true;
        timer->stop();
        QObject::disconnect(socket, nullptr, nullptr, nullptr);
        socket->abort();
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
        QMetaObject::invokeMethod(this, [this, generation]() { finalize(generation); },
                                  Qt::QueuedConnection);
        return;
    }

    for (const QString &address : addresses) {
        m_attempts.append(Attempt{address, true, false});
    }

    // 先把所有槽位建好再发探测：注入的 probe 可能同步回调。
    for (int i = 0; i < m_attempts.size(); ++i) {
        const QString address = m_attempts.at(i).address;
        const auto doneOne = [this, i, generation](bool available) {
            if (generation != m_generation || i >= m_attempts.size()) {
                return;
            }
            Attempt &attempt = m_attempts[i];
            if (!attempt.pending) {
                return;
            }
            attempt.pending = false;
            attempt.available = available;
            bool allDone = true;
            for (const Attempt &item : m_attempts) {
                if (item.pending) {
                    allDone = false;
                    break;
                }
            }
            if (allDone) {
                // 延迟到本轮 start 的循环结束再收尾，避免同步回调清空 m_attempts。
                QMetaObject::invokeMethod(this, [this, generation]() { finalize(generation); },
                                          Qt::QueuedConnection);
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
