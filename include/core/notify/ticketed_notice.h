#ifndef CORE_NOTIFY_TICKETED_NOTICE_H
#define CORE_NOTIFY_TICKETED_NOTICE_H

#include <QDateTime>
#include <QMetaType>
#include <QVector>

// 出票这一件事的**事实**：net 层只负责把回包里的字段冻进这个值对象，
// 文案、HTML、表格样式与本地化全部由 app 层 NotificationService 负责。
// 这样通知模板可以在不启动网络栈的情况下测试，也不会让 net 持有 UI 文案。
namespace core::notify {

enum class TicketedKind {
    Order,     // 普通订单出票
    Candidate  // 候补出票
};

struct TicketedNotice
{
    TicketedKind kind = TicketedKind::Order;
    QDateTime issuedAt;                 // 下单时刻（由 net 层在出票时冻结）
    QString reserveNo;                  // 候补单号；普通订单为空
    QString trainCode;
    QString travelDate;
    QString startStationName;           // 车票始发站
    QString endStationName;             // 车票终点站
    QString fromStationName;            // 本次乘车出发站
    QString toStationName;              // 本次乘车到达站
    QString fromTime;
    QString toTime;
    QString travelTime;
    // 乘客与席别按行对应：邮件表格的一行就是一对。
    QVector<QString> passengers;
    QVector<QChar> seatCodes;
    // 候补汇总：候选日期与候选车次（去重后的展示事实，不含文案）。
    QVector<QString> candidateDates;
    QVector<QString> candidateTrains;
};

} // namespace core::notify

Q_DECLARE_METATYPE(core::notify::TicketedNotice)

#endif // CORE_NOTIFY_TICKETED_NOTICE_H
