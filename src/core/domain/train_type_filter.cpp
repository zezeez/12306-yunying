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
    // 空向量表示"未配置/无过滤器"，必须显示全部（与默认构造一致）；
    // 非空向量表示用户显式设过勾选，即便全 false 也要隐藏全部车型，
    // 不能再回落到 only(空) 的"全部显示"语义。
    if (visible.isEmpty()) {
        return TrainTypeFilter();
    }
    TrainTypeFilter filter;
    const auto &universe = trainTypeUniverse();
    for (const QChar &type : universe) {
        const int index = type.unicode();
        const bool shown = index < visible.size() && visible.at(index);
        if (!shown) {
            filter.setVisible(type, false);
        }
    }
    return filter;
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
