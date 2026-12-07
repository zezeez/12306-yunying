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

} // namespace core
