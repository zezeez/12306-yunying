#ifndef NET_RTT_TRACKER_H
#define NET_RTT_TRACKER_H

#include "net/common/netmetrics.h"
#include "net/transport/http_request.h"

#include <QByteArray>
#include <QMap>
#include <QNetworkReply>
#include <QVector>

class QTimer;

namespace net::http {

// RTT 采样独立成策略对象：只按 reply 记发起时刻，回包一落地就由
// RedirectReplayer 的包装层统一收口，绕过 checkResult 的 handler 也不会
// 让条目常驻。周期汇总通过指标对象发布，传输层不再持有定时器与样本表。
class RttTracker
{
public:
    RttTracker(NetMetrics &metrics, QObject *context);
    ~RttTracker();

    RttTracker(const RttTracker &) = delete;
    RttTracker &operator=(const RttTracker &) = delete;

    void start(QNetworkReply *reply, RttMode mode);
    // 结束一次计时：命中样本则发布指标并返回毫秒数，否则返回 -1。
    int finish(QNetworkReply *reply, QNetworkReply::NetworkError error);
    // 只摘掉计时项，不产生样本（重定向重放 / 业务回调之后）。
    void forget(QNetworkReply *reply);
    void abortAll();
    int pendingCount() const;

private:
    NetMetrics &m_metrics;
    QMap<QNetworkReply *, qint64> m_started;
    QVector<int> m_samples;
    QTimer *m_timer = nullptr;
};

} // namespace net::http

#endif // NET_RTT_TRACKER_H
