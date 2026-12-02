#ifndef CORE_DOMAIN_SUBMIT_DRAFT_H
#define CORE_DOMAIN_SUBMIT_DRAFT_H

#include <QChar>
#include <QPair>
#include <QString>
#include <QVector>

// 一次"选好车次、准备下单"的结果。UI 只负责把这一份值收集齐，
// 网络线程把它冻结进 SubmitCommand 归 orderContext 所有；UI 不再持有会话对象，
// 也不再有跨流程可写的 SubmitTicketInfo 大对象。
struct SubmitTicketDraft {
    QString trainCode;
    QString trainNo;
    QString secretStr;
    QString ypDetailInfo;
    QString date;
    QString startSTationName;
    QString endStationName;
    QString fromStationCode;
    QString fromStationName;
    QString toStationCode;
    QString toStationName;
    QString fromTime;
    QString toTime;
    QString travelTime;
    QVector<QPair<QString, QChar>> submitSeatType;
    QString passengerTicketInfo;
    QString oldPassengerTicketInfo;
    QString bedLevelInfo;
    QString seatDiscountInfo;
};

#endif // CORE_DOMAIN_SUBMIT_DRAFT_H
