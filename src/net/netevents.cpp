#include "net/netevents.h"
#include <QTimer>

NetEvents::NetEvents(QObject *parent) : QObject(parent)
{
    sample_.fill(0, ENETHELPERSTATMAX);
    snapshot_.resize(2);
    snapshot_[0].fill(0, ENETHELPERSTATMAX);
    snapshot_[1].fill(0, ENETHELPERSTATMAX);

    // 每小时广播一次「与上一个小时的差值」，界面用它画收发统计。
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

NetEvents::~NetEvents()
{
}

void NetEvents::inc(enum NETHELPERSTAT stat)
{
    Q_ASSERT(stat < ENETHELPERSTATMAX);
    sample_[stat]++;
}
