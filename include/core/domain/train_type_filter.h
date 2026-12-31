#ifndef CORE_DOMAIN_TRAIN_TYPE_FILTER_H
#define CORE_DOMAIN_TRAIN_TYPE_FILTER_H

#include <QChar>
#include <QSet>
#include <QVector>

namespace core {

// 车型显隐过滤器。
//
// 失效场景：是一个按 ASCII 码索引的 QVector<bool>：空向量既不表示"全部显示"，
// 也不表示"全部隐藏"——过滤逻辑取 showTypes.at(code)，空向量时所有车次都被过滤掉。
// 于是"设置页还没构造/回调没接线"这种 UI 未初始化会表现为"表格全空"，把界面缺陷
// 变成业务结果，且无法在 core 单测里表达"默认显示全部"。
//
// 这里改成显式的、以"隐藏集合"为状态的强类型：空集合 = 全部显示；
// core 只回答"某车型是否显示"，不再接收 256 长的布尔向量，也不再接收
// grabMode/flowBusy 这类界面瞬时状态（见 train_row.h 的说明）。
class TrainTypeFilter
{
public:
    TrainTypeFilter() = default;

    // 全部显示（含未在 UI 里出现过的车型首字母）。
    static TrainTypeFilter all() { return TrainTypeFilter(); }

    // 只显示给定的车型（其余隐藏）。空入参等价于全部显示——调用方"没有过滤器"
    // 不应该等价于"什么都看不到"。
    static TrainTypeFilter only(const QVector<QChar> &visibleTypes);

    // 由 UI 的布尔向量转换：keep 为 true 的下标对应字符保留，其余隐藏。
    // 空向量同样等价于全部显示。
    static TrainTypeFilter fromVisibilityVector(const QVector<bool> &visible);

    void setVisible(QChar type, bool visible);
    bool isVisible(QChar type) const { return !m_hidden.contains(type); }
    bool showsEverything() const { return m_hidden.isEmpty(); }
    QSet<QChar> hiddenTypes() const { return m_hidden; }
    bool operator==(const TrainTypeFilter &other) const { return m_hidden == other.m_hidden; }
    bool operator!=(const TrainTypeFilter &other) const { return !(*this == other); }

private:
    QSet<QChar> m_hidden;
};

} // namespace core

#endif // CORE_DOMAIN_TRAIN_TYPE_FILTER_H
