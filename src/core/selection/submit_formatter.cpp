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
            // P1-6：按稳定身份匹配乘客，不再只按姓名取第一条。
            // 选择串形如 "张三(学生)"，先按 name(typeName) 精确匹配；
            // 若无括号则按纯姓名匹配，但要求唯一命中，否则跳过并记事件，
            // 避免同名乘客错绑证件/漏人。
            const QString &key = passengers[idx];
            int j = -1;
            int nameHits = 0;
            int lastNameHit = -1;
            for (int p = 0; p < ctx.allPassengers.size(); ++p) {
                const Passenger &candidate = ctx.allPassengers[p];
                if (key == candidate.passName + QLatin1Char('(') + candidate.passTypeName + QLatin1Char(')')) {
                    j = p;
                    break;
                }
                if (candidate.passName == key) {
                    ++nameHits;
                    lastNameHit = p;
                }
            }
            if (j < 0 && nameHits == 1) {
                j = lastNameHit; // 纯姓名且唯一：兼容旧格式选择串
            }
            if (j < 0) {
                // 找不到或同名歧义：整条跳过并记事件，不静默用错证件。
                AnalysisEvent event;
                event.kind = AnalysisEvent::Kind::PassengerIdentityAmbiguous;
                event.detail = key;
                build.events.append(event);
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
