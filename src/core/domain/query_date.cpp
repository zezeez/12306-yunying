#include "core/domain/query_date.h"

#include <algorithm>

namespace core {

QString normalizeQueryDate(const QString &stored, const QDate &today,
                           int maxAheadDays)
{
    const QDate parsed = QDate::fromString(stored, QLatin1String(kQueryDateStorageFormat));
    if (!parsed.isValid() || parsed < today) {
        return today.toString(QLatin1String(kQueryDateStorageFormat));
    }
    const int days = std::max(0, maxAheadDays);
    const QDate latest = today.addDays(days);
    const QDate effective = parsed > latest ? latest : parsed;
    return effective.toString(QLatin1String(kQueryDateStorageFormat));
}

bool isStudentTicketDate(const QDate &date)
{
    // 2025-08 起学生优惠票可在每学年内随时使用，不再受寒暑假窗口限制；
    // 只有无效日期不构成可购票日（未填日期的纯算法路径由开关决定）。
    return date.isValid();
}

bool studentTicketEnabled(bool studentSetting, const QString &tourDate)
{
    Q_UNUSED(tourDate);
    return studentSetting;
}

} // namespace core
