#include "net/transport/rtt_tracker.h"
#include "core/domain/literals.h"
#include "core/protocol/http_reply.h"
#include <QTimer>

#include <chrono>
#include <climits>

namespace net::http {

namespace {

// N85：用单调时钟计 RTT。墙钟（QDateTime::currentDateTime）会被 NTP 校时拨动，
// 拨回时会产生负数或超大样本；steady_clock 不受系统时钟调整影响。
qint64 steadyNowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

RttTracker::RttTracker(NetMetrics &metrics, QObject *context)
    : m_metrics(metrics)
{
    m_timer = new QTimer(context);
    // R2-P2-15：QTimer 归属 context（网络线程里的 QObject），不再无父对象地
    // 依赖 metrics 线程上下文；析构仍显式 delete，避免跨线程延迟销毁。
    // 定时器挂在指标对象上（它本来就是网络线程里的 QObject），不依赖组合根对象当上下文。
    QObject::connect(m_timer, &QTimer::timeout, context, [this]() {
        if (m_samples.isEmpty()) {
            return;
        }
        // N85：30 分钟内样本数 * 单样本上限可能超过 int；用 qint64 累加再收敛。
        qint64 total = 0;
        const QVector<int> &samples = m_samples;
        for (const int d : samples) {
            total += d;
        }
        m_metrics.delayUpdated(static_cast<int>(total / static_cast<qint64>(m_samples.size())));
        m_samples.clear();
    });
    m_timer->setInterval(30 * 60 * 1000);
    m_timer->start();
}

RttTracker::~RttTracker()
{
    // R2-P2-15：QTimer 现在归属 context（父对象），由 Qt 回收，不在这里 delete，
    // 否则父对象先销毁子对象时会 double-delete。必须先 stop 并断开 timeout，
    // 因为 lambda 捕获了 this；context 只要还活着，定时器就不会误触发悬空 this。
    if (m_timer) {
        m_timer->stop();
        QObject::disconnect(m_timer, nullptr, m_timer->parent(), nullptr);
        m_timer = nullptr;
    }
}

void RttTracker::start(QNetworkReply *reply, RttMode mode)
{
    if (!reply || mode == RttMode::Skip) {
        return;
    }
    m_started.insert(reply, steadyNowMs());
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
    // R2-P2-15：用户主动取消（abort）不是网络质量问题，不能记 -1 污染质量序列。
    // 关停期的 abortAll 也会走这里，同样不计入失败样本。
    if (error == QNetworkReply::OperationCanceledError) {
        return -1;
    }
    // R2-P2-15：3xx（重定向/超限）不是最终响应，本身不应进 RTT 样本；
    // 真正的采样点是对最终 200 的 finish。这里直接跳过，避免重定向跳数
    // 把平均延迟拉偏。
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (core::isRedirectStatus(status)) {
        return -1;
    }
    if (error != QNetworkReply::NoError) {
        m_metrics.networkQualityUpdated(-1);
        return -1;
    }
    if (sample) {
        // N85：单调时钟差值，正常情况下非负；钳制负样本兜底异常，避免污染均值。
        const qint64 elapsed = steadyNowMs() - sample;
        const int rtt = static_cast<int>(qMin<qint64>(qMax<qint64>(0, elapsed), INT_MAX));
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
