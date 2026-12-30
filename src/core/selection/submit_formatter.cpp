#include "core/selection/submit_formatter.h"

#include "core/domain/order_limits.h"
#include "core/domain/passenger_type.h"
#include "core/domain/query_date.h"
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
    const bool studentTicket =
        core::studentTicketEnabled(ctx.grabSetting.isStudent, ctx.tourDate);
    if (passengers.size() > core::kMaxPassengersPerOrder) {
        // initDc 的 maxTicketNum 限制单笔订单人数；不静默截断，整轮交失败出口。
        AnalysisEvent event;
        event.kind = AnalysisEvent::Kind::PassengerLimitExceeded;
        event.detail = QString::number(passengers.size());
        build.events.append(event);
        return build;
    }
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
        // initDc 学生票的 ticket_seat_codeMap['3'] 只有一等座/二等座；
        // 兜底拦住商务座等不支持席别（即使上层直接传了 picks 也不混入提交串）。
        if (studentTicket && !core::SeatTypeCatalog::isStudentTicketSubmitCode(code)) {
            AnalysisEvent event;
            event.kind = AnalysisEvent::Kind::SeatTypeNotAllowed;
            event.seatColumn = pick.column;
            event.seatName = pick.name;
            build.events.append(event);
            continue;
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
            // passengerTicketStr 报本轮实际购买的票种：initDc 学生票查询（0X00）
            // 只允许学生票票种，非学生身份不可提交；非学生模式则把学生降级为成人。
            const QString passType =
                core::effectivePassengerTypeCode(chosen->passType, studentTicket);
            if (passType.isEmpty()) {
                AnalysisEvent event;
                event.kind = AnalysisEvent::Kind::PassengerTypeNotAllowed;
                event.detail = chosen->displayName();
                build.events.append(event);
                continue;
            }
            info.seatTypes.append(QPair<QString, QChar>(chosen->passName, code));
            // oldPassengerStr 报名册原始 passenger_type，与官网 getOldPassengers() 一致，
            // 不随购票模式降级，否则服务端会把学生身份误当成成人身份核验。
            submitStr.append(QStringLiteral("%1,0,%2,%3,%4,%5,%6,N,%7_")
                                 .arg(code, passType,
                                      chosen->passName.toUtf8().toPercentEncoding(),
                                      chosen->passIdTypeCode,
                                      chosen->passIdNo, chosen->mobile,
                                      chosen->allEncStr));
            oldStr.append(QStringLiteral("%1,%2,%3,%4_")
                              .arg(chosen->passName.toUtf8().toPercentEncoding(),
                                   chosen->passIdTypeCode, chosen->passIdNo,
                                   chosen->passType));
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
