#ifndef CORE_SELECTION_TRAIN_SELECTOR_H
#define CORE_SELECTION_TRAIN_SELECTOR_H

#include <QSet>
#include <QString>
#include <QVector>

#include <optional>

#include "core/domain/train_identify_key.h"
#include "core/selection/selection_snapshot.h"
#include "core/selection/ticket_matrix.h"

namespace core {

// 车次发车时间是否落在“优先时间段”内。
// 等价于原先 ConfigData::isTimeInRange，但只依赖配置快照，便于在 core 内测试。
bool timeInRange(const TrainPrioSetting &prio, int hour, int minute);

namespace analysis {

// 车次候选过滤流水线。
//
// 四条挑选规则（余票充足 / 勾选顺序 / 行程最短 / 最早发车）原本各自抄了
// 一遍「空行、冻结车次、未勾选、指定车次号」这几步前置判断，抄漏一处就
// 是一条规则与别的规则行为不一致。这里把它们收成一处：规则只负责在通过
// 过滤的候选里排序。
class TrainCandidateFilter
{
public:
    TrainCandidateFilter(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                         const QSet<core::TrainIdentifyKey> &selectedTrains,
                         const QString &trainCode);

    // 前置过滤：空行、余票矩阵为空、冻结车次、指定车次号不匹配。
    bool accepts(int index) const;
    // 前置过滤 + 用户勾选过这一趟车。
    bool acceptsChecked(int index) const;
    // 偏好条件（可关闭）：G/D 偏好、优先时间段。规则决定要不要套用。
    bool matchesPreference(int index) const;
    // 这一行的车次身份。
    core::TrainIdentifyKey labelOf(int index) const;

private:
    const SelectionSnapshot &m_snapshot;
    const TicketMatrix &m_matrix;
    const QSet<core::TrainIdentifyKey> &m_selectedTrains;
    QString m_trainCode;
    // 每行的车次身份在构造时算一次；accepts/acceptsChecked 会对同一行反复
    // 取键（冻结判断 + 勾选判断 + 两轮扫描），原先每次都要查两次站名表并拼
    // 三个字段。快照在过滤器生命周期内不变，缓存是安全的。
    QVector<core::TrainIdentifyKey> m_labels;
};

// 车次挑选。
class TrainSelector
{
public:
    // 按规则挑一趟车。rule 必须是已解析的规则（见 resolveRule）。
    //
    // seatTypes 决定"够票"按哪些席别算；selectedTrains 是用户勾选的车次；
    // trainCode 非空表示只认那一趟车（经停查询按车次号命中）。
    static TrainSelection select(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                                 TrainRule rule, const QList<QString> &seatTypes,
                                 const QSet<core::TrainIdentifyKey> &selectedTrains,
                                 int passengerCount, const QString &trainCode);

    // 规则解析：显式指定优先；否则按配置快照里的四条优先级开关。
    //
    // 四条开关一条都没开时回落到「余票充足优先」。既有实现里 selectTrain 与
    // analyze 各走一半（前者判"没选到"，后者回落到余票充足），同一个配置
    // 两种结果；现在只有这一条路径。
    static TrainRule resolveRule(const TrainPrioSetting &prio, std::optional<TrainRule> explicitRule);

    // 选中的车次的可读描述。
    static SelectedTrain describe(const SelectionSnapshot &snapshot, int index);
};

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_TRAIN_SELECTOR_H
