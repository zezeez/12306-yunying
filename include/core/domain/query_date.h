#ifndef CORE_DOMAIN_QUERY_DATE_H
#define CORE_DOMAIN_QUERY_DATE_H

#include <QDate>
#include <QString>

namespace core {

// 配置里查询日期的存储格式。控件与 core 共用这一份，避免两边各写一次格式串。
constexpr const char *kQueryDateStorageFormat = "yyyy-MM-dd";

// 把配置里的日期夹到 [today, today + maxAheadDays]：
// 空值、历史日期与超出可查询范围的未来日期都回落到 today。
// 规则在这里，视图只负责把结果显示到日期控件并同步配置。
QString normalizeQueryDate(const QString &stored, const QDate &today,
                           int maxAheadDays = 14);

// 学生优惠票自 2025-08 优化后，每学年（10/1–次年 9/30）4 次单程优惠票
// 可在学年内随时使用，不再限定寒暑假窗口；这里仅排除无效日期。
bool isStudentTicketDate(const QDate &date);

// 学生票开关 + 乘车日期 → 本轮是否真正按学生票办理。
// 学生票全年可购，只取决于开关；tourDate 保留在签名里兼容调用方
// （校验/日志仍会带上乘车日期）。
bool studentTicketEnabled(bool studentSetting, const QString &tourDate);

} // namespace core

#endif // CORE_DOMAIN_QUERY_DATE_H
