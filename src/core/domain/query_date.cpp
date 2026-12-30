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
    if (!date.isValid()) {
        return false;
    }
    // 6/1–9/30 覆盖 6~9 月全月，12/1–3/31 覆盖 12 月与 1~3 月全月。
    const int month = date.month();
    return (month >= 6 && month <= 9) || month == 12 || (month >= 1 && month <= 3);
}

bool studentTicketEnabled(bool studentSetting, const QString &tourDate)
{
    if (!studentSetting) {
        return false;
    }
    const QDate date = QDate::fromString(tourDate, QLatin1String(kQueryDateStorageFormat));
    if (!date.isValid()) {
        return true;
    }
    return isStudentTicketDate(date);
}

} // namespace core
