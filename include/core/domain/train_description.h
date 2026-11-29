#ifndef CORE_DOMAIN_TRAIN_DESCRIPTION_H
#define CORE_DOMAIN_TRAIN_DESCRIPTION_H

#include <QString>

namespace core {

// 车次标识："G1 (北京南 上海虹桥)"。
// 这个字符串同时是冻结车次表、已选车次集合、车次索引表的主键，
// 所以全项目只能通过这两个函数生成，禁止各处手工拼接（历史上漏过右括号）。
QString trainLabel(const QString &trainCode, const QString &fromStation, const QString &toStation);

// 列表展示用："G1 (北京南 上海虹桥 08:00-12:30 04:30)"。
QString trainLabelWithTime(const QString &trainCode, const QString &fromStation, const QString &toStation,
                           const QString &startTime, const QString &arriveTime, const QString &spendTime);

// 拿短标签去"已选车次"列表里做前缀匹配时用的串："G1 (北京南 上海虹桥 "。
// 列表项是 trainLabelWithTime，短标签少了时刻却多一个右括号，
// 直接 startsWith 永远落空（预订按钮点了没反应就是这个原因）。
QString trainLabelMatchPrefix(const QString &trainLabel);

} // namespace core

#endif // CORE_DOMAIN_TRAIN_DESCRIPTION_H
