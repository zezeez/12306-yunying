#include "core/selection/submit_formatter.h"

#include "core/domain/passenger_type.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/ticket_count.h"

namespace core {
namespace analysis {

SubmitBuild SubmitFormatter::build(const SelectionSnapshot &snapshot, const TicketMatrix &matrix,
                                    int trainIndex, const QVector<SeatPick> &seats)
{
    SubmitBuild build;
    SubmitInfo &info = build.info;
    const SelectionContext &ctx = snapshot.context;
    const QList<Passenger> &passengers = ctx.passengerItems;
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
        if (code == core::SeatTypeCatalog::unsupportedCode()) {
            AnalysisEvent event;
            event.kind = AnalysisEvent::Kind::SeatTypeUnsupported;
            event.seatColumn = pick.column;
            event.seatName = pick.name;
            build.events.append(event);
            info.unsupportedSeatTypes.append(pick.name);
            continue;
        }
        // 无座：二等座这一列有数据就落到二等座，没这一席别才退回硬座。
        if (code == core::SeatTypeCatalog::submitCodeOfField(EWZNUM)) {
            const core::TicketCount secondClass(
                ticketCountOf(matrix, trainIndex, core::SeatTypeCatalog::ticketIndex(EZENUM)));
            code = secondClass.isUnknown()
                       ? core::SeatTypeCatalog::submitCodeOfField(EYZNUM)
                       : core::SeatTypeCatalog::submitCodeOfField(EZENUM);
        }
        for (int k = 0; k < pick.taken; ++k, idx++) {
            if (idx >= passengers.size()) {
                break;
            }
            // 身份来自选择模型里的 Passenger 值对象；匹配只走 operator==
            // （姓名 + 证件号 + 票种），展示串不参与，同名成人/学生不会互串。
            const Passenger &wanted = passengers[idx];
            if (wanted.isEmpty()) {
                AnalysisEvent event;
                event.kind = AnalysisEvent::Kind::PassengerIdentityAmbiguous;
                event.detail = wanted.displayName();
                build.events.append(event);
                continue;
            }
            const int found = ctx.allPassengers.indexOf(wanted);
            const Passenger *chosen = nullptr;
            if (found >= 0) {
                chosen = &ctx.allPassengers[found];
            } else if (ctx.allPassengers.isEmpty()) {
                // 没有网络资料快照时（纯算法用例/旧调用方），选中值本身就是
                // 当前已知的全部资料；不拿展示串去猜另一条记录。
                chosen = &wanted;
            }
            if (!chosen) {
                // 网络侧有完整名单却找不到这个身份：整条跳过并记事件，
                // 不静默用同名另一人的证件顶上。
                AnalysisEvent event;
                event.kind = AnalysisEvent::Kind::PassengerIdentityAmbiguous;
                event.detail = wanted.displayName();
                build.events.append(event);
                continue;
            }
            info.seatTypes.append(QPair<QString, QChar>(chosen->passName, code));
            const QString passType =
                core::effectivePassengerTypeCode(chosen->passType, ctx.grabSetting.isStudent);
            submitStr.append(QStringLiteral("%1,0,%2,%3,%4,%5,%6,N,%7_")
                                 .arg(code, passType,
                                      chosen->passName.toUtf8().toPercentEncoding(),
                                      chosen->passIdTypeCode,
                                      chosen->passIdNo, chosen->mobile,
                                      chosen->allEncStr));
            oldStr.append(QStringLiteral("%1,%2,%3,%4_")
                              .arg(chosen->passName.toUtf8().toPercentEncoding(),
                                   chosen->passIdTypeCode, chosen->passIdNo,
                                   passType));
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
