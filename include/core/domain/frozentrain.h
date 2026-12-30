#ifndef FROZENTRAIN_H
#define FROZENTRAIN_H

#include <QList>
#include <QMap>
#include <QSet>

#include "core/domain/train_identify_key.h"

// 冻结车次表：记录哪些车次正在被别的进程占用、暂时不能提交。
//
// 键是结构化的车次身份（core::TrainIdentifyKey），不是拼出来的串：
// 冻结表与选车算法、界面看到的是同一趟车，不会出现"界面说没冻结、
// 算法说冻结了"这种对不上的情况。
//
// 这里是纯值类型：不继承 QObject、没有 QTimer、没有信号。1Hz 的超时推进
// 由 net 层的 NetworkStack 驱动，每拍调用 tick()。线程亲和性因此留在
// 构造计时器的网络线程，core 不隐式携带"必须在哪个线程使用"的约束。
class FrozenTrain
{
public:
    FrozenTrain() = default;

    // 返回 true 表示本表从空变为非空：调用方据此启动外部 tick 驱动。
    bool addFrozenTrain(const core::TrainIdentifyKey &trainKey, int seconds);
    void removeFrozenTrain(const core::TrainIdentifyKey &trainKey);
    bool queryTrainIsFrozen(const core::TrainIdentifyKey &trainKey) const;
    // 给 SelectionContext 用的值快照：一次拷贝，分析期间不再读这张活表。
    QSet<core::TrainIdentifyKey> snapshot() const;
    // 带剩余秒数的值快照（供界面展示冻结列表与倒计时）。
    QMap<core::TrainIdentifyKey, int> remainingSnapshot() const;
    // 手动解冻：清空整张表。
    void clear();

    // 由 net 层的定时器调用：所有剩余秒数减一，清除到期项。
    // removed（调用方提供）回填本拍被移除的车次，供上层判断集合是否真正变化；
    // 返回 true 表示仍有未到期的冻结车次（false 时调用方可停止计时器）。
    bool tick(QList<core::TrainIdentifyKey> *removed = nullptr);

private:
    QMap<core::TrainIdentifyKey, int> frozenTrain;
};

#endif // FROZENTRAIN_H
