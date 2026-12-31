#ifndef NET_IFROZENTRAINSERVICE_H
#define NET_IFROZENTRAINSERVICE_H

#include <QList>
#include <QMap>
#include <QObject>

#include "core/domain/train_identify_key.h"

// 冻结车次子域对界面的唯一接口：查询快照、手动解冻、清空，以及快照推送。
//
// 从 IQueryService 拆出的第一个子域：冻结表由下单/查票两侧共享，
// 变化原因（冻结策略与倒计时）与余票查询本身无关，独立成接口后
// 实现、代理与测试替身只覆盖这 3 个命令 + 1 条信号。
//
// 线程契约：
//   * 三个命令入口只能在网络线程执行，界面经 NetworkExecutor::post() 投递；
//   * frozenTrainsUpdated 在网络线程 emit，载荷是值快照（键=结构化车次身份，
//     值=剩余冻结秒数），界面用 QueuedConnection 接收；空表也会发空 Map 供清空界面。
class IFrozenTrainService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IFrozenTrainService() override = default;

    // 请求当前冻结表快照（结果经 frozenTrainsUpdated 推回）。
    virtual void requestFrozenTrainSnapshot() = 0;
    // 手动解冻指定车次：键去重后逐个移除，每移除一个广播一次最新快照。
    virtual void removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys) = 0;
    // 清空全部冻结车次。
    virtual void clearFrozenTrains() = 0;

signals:
    // 冻结表变化（新增冻结、1Hz 倒计时到期移除、手动解冻）或手动请求快照时发出。
    void frozenTrainsUpdated(const QMap<core::TrainIdentifyKey, int> &frozenTrains);
};

#endif // NET_IFROZENTRAINSERVICE_H
