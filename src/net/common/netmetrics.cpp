#include "net/common/netmetrics.h"

#include <QTimer>

NetMetrics::NetMetrics(QObject *parent) : QObject(parent)
{
    sample_.fill(0, ENETHELPERSTATMAX);
    snapshot_.resize(2);
    snapshot_[0].fill(0, ENETHELPERSTATMAX);
    snapshot_[1].fill(0, ENETHELPERSTATMAX);

    snapTimer = new QTimer(this);
    connect(snapTimer, &QTimer::timeout, this, [this]() {
        snapshot_[1] = snapshot_[0];
        snapshot_[0] = sample_;
        QVector<int> v;
        v.reserve(snapshot_[0].size());
        for (int i = 0; i < snapshot_[0].size(); i++) {
            v.append(snapshot_[0][i] - snapshot_[1][i]);
        }
        emit statisticsUpdated(v);
    });
    snapTimer->setInterval(60 * 60 * 1000);
    snapTimer->start();
}

NetMetrics::~NetMetrics() = default;

void NetMetrics::inc(NETHELPERSTAT stat)
{
    Q_ASSERT(stat < ENETHELPERSTATMAX);
    sample_[stat]++;
}
