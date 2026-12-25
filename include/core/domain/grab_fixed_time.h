#ifndef CORE_DOMAIN_GRAB_FIXED_TIME_H
#define CORE_DOMAIN_GRAB_FIXED_TIME_H

#include <QDate>
#include <QDateTime>
#include <QString>

namespace core {

// 定时抢票目标日期的统一格式（与 kQueryDateStorageFormat 同形，但语义独立）。
constexpr const char *kGrabTicketDateStorageFormat = "yyyy-MM-dd";

// 把配置里的日期规范化为 yyyy-MM-dd：
//   * 哨兵值 "0"、空值或无法解析的值 → 明天（避免被界面误读成"今天"）；
//   * 旧格式 "MM-dd" → 当年该月日，已过去则顺延到次年；
//   * "yyyy-MM-dd" → 原样保留（是否已过去由 grabFixedTarget 判定）。
QString normalizeGrabTicketDate(const QString &stored, const QDate &today);

// 由规范化日期 + 时/分/秒组装本次要等待的目标时刻。
// 绝不把已过去的日期静默顺延到次年；返回 <= now 的时刻时，调用方必须给出
// 可见错误并阻止启动，避免用户以为预约了明天却直接开抢或排到明年。
QDateTime grabFixedTarget(const QString &normalizedDate, int hour, int minute, int second,
                          const QDateTime &now);

} // namespace core

#endif // CORE_DOMAIN_GRAB_FIXED_TIME_H
