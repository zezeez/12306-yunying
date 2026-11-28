#ifndef CORE_DATA_CANDIDATE_END_MINUTES_H
#define CORE_DATA_CANDIDATE_END_MINUTES_H

#include <QList>

namespace core {

// 候补截止时间下拉框的选项：索引存进配置，界面与读配置的地方共用这一张表，
// 避免两边各写一份、长度或顺序不一致时静默映射到错误的值。
const QList<int> &candidateEndMinutes();

} // namespace core

#endif // CORE_DATA_CANDIDATE_END_MINUTES_H
