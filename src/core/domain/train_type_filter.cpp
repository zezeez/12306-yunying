#include "core/domain/train_type_filter.h"

namespace core {

namespace {

// 12306 车次首字母的取值域：字母 + 少量数字车型（如 '5'/'1'/'d' 这类
// "智能/复兴/动感"标记用的字符）。only() 需要知道"全集"，才能把没被点名的
// 车型标记为隐藏。
const QVector<QChar> &trainTypeUniverse()
{
    static const QVector<QChar> types = [] {
        QVector<QChar> result;
        for (char c = 'A'; c <= 'Z'; ++c) {
            result.append(QChar(c));
        }
        for (char c = 'a'; c <= 'z'; ++c) {
            result.append(QChar(c));
        }
        for (char c = '0'; c <= '9'; ++c) {
            result.append(QChar(c));
        }
        return result;
    }();
    return types;
}

} // namespace

TrainTypeFilter TrainTypeFilter::only(const QVector<QChar> &visibleTypes)
{
    TrainTypeFilter filter;
    if (visibleTypes.isEmpty()) {
        return filter;  // 空入参 = 没有过滤器 = 全部显示
    }
    QSet<QChar> visible;
    for (const QChar type : visibleTypes) {
        visible.insert(type);
    }
    const auto &universe = trainTypeUniverse();
    for (const QChar type : universe) {
        if (!visible.contains(type)) {
            filter.m_hidden.insert(type);
        }
    }
    return filter;
}

TrainTypeFilter TrainTypeFilter::fromVisibilityVector(const QVector<bool> &visible)
{
    if (visible.isEmpty()) {
        return TrainTypeFilter();
    }
    QVector<QChar> types;
    for (int i = 0; i < visible.size(); ++i) {
        if (visible.at(i)) {
            types.append(QChar(ushort(i)));
        }
    }
    // 全为 true（含越界字符）时 only() 不会隐藏任何合法车型，语义与"全部显示"一致。
    return only(types);
}

void TrainTypeFilter::setVisible(QChar type, bool visible)
{
    if (visible) {
        m_hidden.remove(type);
    } else {
        m_hidden.insert(type);
    }
}

} // namespace core
