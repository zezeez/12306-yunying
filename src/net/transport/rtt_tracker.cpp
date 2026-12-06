#include "net/transport/rtt_tracker.h"
#include "core/domain/literals.h"
#include <QDateTime>
#include <QTimer>

namespace net::http {

RttTracker::RttTracker(NetMetrics &metrics, QObject *context)
    : m_metrics(metrics)
{
    m_timer = new QTimer;
    // 定时器挂在指标对象上（它本来就是网络线程里的 QObject），不依赖组合根对象当上下文。
    QObject::connect(m_timer, &QTimer::timeout, context, [this]() {
        if (m_samples.isEmpty()) {
            return;
        }
        int total = 0;
        const QVector<int> &samples = m_samples;
        for (const int d : samples) {
            total += d;
        }
        m_metrics.delayUpdated(static_cast<int>(total / m_samples.size()));
        m_samples.clear();
    });
    m_timer->setInterval(30 * 60 * 1000);
    m_timer->start();
}

RttTracker::~RttTracker()
{
    delete m_timer;
}

void RttTracker::start(QNetworkReply *reply, RttMode mode)
{
    if (!reply || mode == RttMode::Skip) {
        return;
    }
    m_started.insert(reply, QDateTime::currentDateTime().toMSecsSinceEpoch());
}

void RttTracker::forget(QNetworkReply *reply)
{
    m_started.remove(reply);
}

int RttTracker::finish(QNetworkReply *reply, QNetworkReply::NetworkError error)
{
    const qint64 sample = m_started.value(reply);
    m_started.remove(reply);
    if (reply->request().url().host() != _("kyfw.12306.cn")) {
        return -1;
    }
    if (error != QNetworkReply::NoError) {
        m_metrics.networkQualityUpdated(-1);
        return -1;
    }
    if (sample) {
        const int rtt = int(QDateTime::currentDateTime().toMSecsSinceEpoch() - sample);
        m_samples.append(rtt);
        m_metrics.networkQualityUpdated(rtt);
        return rtt;
    }
    return 0;
}

void RttTracker::abortAll()
{
    if (m_timer) {
        m_timer->stop();
    }
    m_started.clear();
}

int RttTracker::pendingCount() const
{
    return static_cast<int>(m_started.size());
}

} // namespace net::http
