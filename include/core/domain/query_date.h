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

// 官网学生票乘车日期窗口：暑假 6/1–9/30、寒假 12/1–3/31（含首尾）。
// 其余日期不办理学生票业务，本轮按成人票办理。
bool isStudentTicketDate(const QDate &date);

// 学生票开关 + 乘车日期 → 本轮是否真正按学生票办理。
// 日期为空/非法（纯算法用例未填日期）时尊重开关，不做窗口裁剪。
bool studentTicketEnabled(bool studentSetting, const QString &tourDate);

} // namespace core

#endif // CORE_DOMAIN_QUERY_DATE_H
