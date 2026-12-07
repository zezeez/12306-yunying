#ifndef FROZENTRAIN_H
#define FROZENTRAIN_H
#include <QMap>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QObject>

#include "core/domain/train_identify_key.h"

// 冻结车次表：记录哪些车次正在被别的进程占用、暂时不能提交。
//
// 键是结构化的车次身份（core::TrainIdentifyKey），不是拼出来的串：
// 冻结表与选车算法、界面看到的是同一趟车，不会出现"界面说没冻结、
// 算法说冻结了"这种对不上的情况。
class FrozenTrain : public QObject
{
    Q_OBJECT
public:
    FrozenTrain(QObject *parent = nullptr);
    ~FrozenTrain();
    void addFrozenTrain(const core::TrainIdentifyKey &trainKey, int seconds);
    void removeFrozenTrain(const core::TrainIdentifyKey &trainKey);
    bool queryTrainIsFrozen(const core::TrainIdentifyKey &trainKey);
    // 给 SelectionContext 用的值快照：一次拷贝，分析期间不再读这张活表。
    QSet<core::TrainIdentifyKey> snapshot() const;
    void detectFrozenTimeout();

signals:
    void frozenChanged(const core::TrainIdentifyKey &trainKey, bool frozen);
private:
    QMap<core::TrainIdentifyKey, int> frozenTrain;
    QTimer frozenTimer;
};

#endif // FROZENTRAIN_H
