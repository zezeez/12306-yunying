#include "core/domain/grab_fixed_time.h"

#include <QTime>

namespace core {

namespace {
constexpr const char *kLegacyFormat = "MM-dd";
constexpr const char *kStorageFormat = kGrabTicketDateStorageFormat;

QDate dateOfNextYear(const QDate &date)
{
    const int year = date.year() + 1;
    if (QDate::isValid(year, date.month(), date.day())) {
        return QDate(year, date.month(), date.day());
    }
    // 2/29 落到次年平年时取 2/28，而不是让 QDate 失效。
    return QDate(year, date.month(), date.daysInMonth());
}
} // namespace

QString normalizeGrabTicketDate(const QString &stored, const QDate &today)
{
    const QString text = stored.trimmed();
    if (text.isEmpty() || text == QStringLiteral("0")) {
        return today.addDays(1).toString(QLatin1String(kStorageFormat));
    }
    const QDate full = QDate::fromString(text, QLatin1String(kStorageFormat));
    if (full.isValid()) {
        return text;
    }
    const QDate legacy = QDate::fromString(text, QLatin1String(kLegacyFormat));
    if (legacy.isValid()) {
        QDate target(today.year(), legacy.month(), legacy.day());
        if (!target.isValid()) {
            target = QDate(today.year(), legacy.month(), legacy.daysInMonth());
        }
        if (target < today) {
            target = dateOfNextYear(target);
        }
        return target.toString(QLatin1String(kStorageFormat));
    }
    return today.addDays(1).toString(QLatin1String(kStorageFormat));
}

QDateTime grabFixedTarget(const QString &normalizedDate, int hour, int minute, int second,
                          const QDateTime &now)
{
    const QTime time(hour, minute, second);
    if (!time.isValid()) {
        return QDateTime();
    }
    QDate target = QDate::fromString(normalizedDate.trimmed(), QLatin1String(kStorageFormat));
    if (!target.isValid()) {
        target = QDate::fromString(normalizeGrabTicketDate(normalizedDate, now.date()),
                                   QLatin1String(kStorageFormat));
    }
    if (!target.isValid()) {
        return QDateTime();
    }
    // 已过去的日期按原值返回，由调用方校验 <= now 并阻止启动，不静默推到次年。
    return QDateTime(target, time);
}

} // namespace core
