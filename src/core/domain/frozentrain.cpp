#include "core/domain/frozentrain.h"
#include <QDebug>
#include <QObject>

FrozenTrain::FrozenTrain(QObject *parent) : QObject(parent)
{
    frozenTimer.setInterval(1000);
    connect(&frozenTimer, &QTimer::timeout, this, &FrozenTrain::detectFrozenTimeout);
}

FrozenTrain::~FrozenTrain()
{

}

void FrozenTrain::addFrozenTrain(const core::TrainIdentifyKey &trainKey, int seconds)
{
    frozenTrain.insert(trainKey, seconds);
    emit frozenChanged(trainKey, true);
    if (!frozenTimer.isActive()) {
        frozenTimer.start();
    }
}

void FrozenTrain::removeFrozenTrain(const core::TrainIdentifyKey &trainKey)
{
    frozenTrain.remove(trainKey);
    emit frozenChanged(trainKey, false);
    if (frozenTrain.isEmpty() && frozenTimer.isActive()) {
        frozenTimer.stop();
    }
}

bool FrozenTrain::queryTrainIsFrozen(const core::TrainIdentifyKey &trainKey)
{
    return frozenTrain.find(trainKey) != frozenTrain.end();
}

QSet<core::TrainIdentifyKey> FrozenTrain::snapshot() const
{
    QSet<core::TrainIdentifyKey> result;
    for (auto it = frozenTrain.constBegin(); it != frozenTrain.constEnd(); ++it) {
        result.insert(it.key());
    }
    return result;
}

void FrozenTrain::detectFrozenTimeout()
{
    QMap<core::TrainIdentifyKey, int>::iterator it;
    int remainSeconds;
    for (it = frozenTrain.begin();
         it != frozenTrain.end();
         ) {
        remainSeconds = it.value();
        remainSeconds--;
        it.value() = remainSeconds;
        if (remainSeconds <= 0) {
            qDebug() << "remove" << it.key() << "because timeout";
            emit frozenChanged(it.key(), false);
            it = frozenTrain.erase(it);
        } else {
            it++;
        }
    }
    if (frozenTrain.isEmpty()) {
        frozenTimer.stop();
    }
}
