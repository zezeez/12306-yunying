#include "core/domain/frozentrain.h"

bool FrozenTrain::addFrozenTrain(const core::TrainIdentifyKey &trainKey, int seconds)
{
    const bool wasEmpty = frozenTrain.isEmpty();
    frozenTrain.insert(trainKey, seconds);
    return wasEmpty;
}

void FrozenTrain::removeFrozenTrain(const core::TrainIdentifyKey &trainKey)
{
    frozenTrain.remove(trainKey);
}

bool FrozenTrain::queryTrainIsFrozen(const core::TrainIdentifyKey &trainKey) const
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

QMap<core::TrainIdentifyKey, int> FrozenTrain::remainingSnapshot() const
{
    return frozenTrain;
}

void FrozenTrain::clear()
{
    frozenTrain.clear();
}

bool FrozenTrain::tick(QList<core::TrainIdentifyKey> *removed)
{
    if (removed != nullptr) {
        removed->clear();
    }
    for (auto it = frozenTrain.begin(); it != frozenTrain.end();) {
        if (--it.value() <= 0) {
            if (removed != nullptr) {
                removed->append(it.key());
            }
            it = frozenTrain.erase(it);
        } else {
            ++it;
        }
    }
    return !frozenTrain.isEmpty();
}
