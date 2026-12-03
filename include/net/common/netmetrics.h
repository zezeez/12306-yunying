#ifndef NET_NETMETRICS_H
#define NET_NETMETRICS_H

#include "net/common/nettypes.h"

#include <QObject>
#include <QVector>

class QTimer;

// 网络指标：计数、小时快照与 RTT 展示数据。
//
// 只在网络线程里 inc()；界面通过 QueuedConnection 接收值拷贝的快照，
// 不跨线程直接读 sample_。定时器从构造时刻起每 60 分钟广播一次差值。
class NetMetrics : public QObject
{
    Q_OBJECT
public:
    explicit NetMetrics(QObject *parent = nullptr);
    ~NetMetrics() override;

    void inc(NETHELPERSTAT stat);

signals:
    void statisticsUpdated(const QVector<int> &values);
    void delayUpdated(int milliseconds);
    void networkQualityUpdated(int milliseconds);

private:
    QVector<int> sample_;
    QVector<QVector<int>> snapshot_;
    QTimer *snapTimer = nullptr;
};

#endif // NET_NETMETRICS_H
