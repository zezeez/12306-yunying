#include "core/selection/submit_formatter.h"

#include "core/domain/seat_type_catalog.h"

namespace core {
namespace analysis {

SubmitBuild SubmitFormatter::build(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                                    int trainIndex, const QVector<SeatPick> &seats)
{
    SubmitBuild build;
    SubmitInfo &info = build.info;
    const SelectionContext &ctx = snapshot.context;
    const QStringList &passengers = ctx.passengers;
    QString submitStr;
    QString oldStr;
    int idx = 0;

    for (int i = 0; i < seats.size(); ++i) {
        if (i >= passengers.size()) {
            break;
        }
        if (idx >= passengers.size()) {
            break;
        }
        const SeatPick &pick = seats[i];
        QChar code = core::SeatTypeCatalog::submitCodeOfTicketIndex(pick.column);
        if (code == QChar('0')) {
            AnalysisEvent event;
            event.kind = AnalysisEvent::Kind::SeatTypeUnsupported;
            event.seatColumn = pick.column;
            event.seatName = pick.name;
            build.events.append(event);
            info.unsupportedSeatTypes.append(pick.name);
            continue;
        }
        // 无座
        if (code == QChar('W')) {
            code = ticketCountOf(matrix, trainIndex, core::SeatTypeCatalog::ticketIndex(EZENUM))
                           != -1
                       ? QChar('O')
                       : QChar('1'); // 二等座 : 硬座
        }
        for (int k = 0; k < pick.taken; ++k) {
            if (idx >= passengers.size()) {
                break;
            }
            int j = 0;
            for (; j < ctx.allPassengers.size(); ++j) {
                if (ctx.allPassengers[j].passName == passengers[idx]) {
                    break;
                }
            }
            if (j >= ctx.allPassengers.size()) {
                idx++;
                continue;
            }
            info.seatTypes.append(QPair<QString, QChar>(ctx.allPassengers[j].passName, code));
            const QString passType =
                ctx.grabSetting.isStudent
                    ? ctx.allPassengers[j].passType
                    : (ctx.allPassengers[j].passType == QStringLiteral("3") ? QStringLiteral("1")
                                                                            : ctx.allPassengers[j].passType);
            submitStr.append(QStringLiteral("%1,0,%2,%3,%4,%5,%6,N,%7_")
                                 .arg(code, passType,
                                      ctx.allPassengers[j].passName.toUtf8().toPercentEncoding(),
                                      ctx.allPassengers[j].passIdTypeCode,
                                      ctx.allPassengers[j].passIdNo, ctx.allPassengers[j].mobile,
                                      ctx.allPassengers[j].allEncStr));
            oldStr.append(QStringLiteral("%1,%2,%3,%4_")
                              .arg(ctx.allPassengers[j].passName.toUtf8().toPercentEncoding(),
                                   ctx.allPassengers[j].passIdTypeCode, ctx.allPassengers[j].passIdNo,
                                   passType));
            idx++;
        }
    }
    if (submitStr.length() > 0) {
        submitStr.truncate(submitStr.length() - 1);
    }
    submitStr.replace(QStringLiteral(","), QStringLiteral("%2C"));
    oldStr.replace(QStringLiteral(","), QStringLiteral("%2C"));

    info.submitTicketInfo = std::move(submitStr);
    info.oldPassengerTicketInfo = std::move(oldStr);
    return build;
}

} // namespace analysis
} // namespace core
