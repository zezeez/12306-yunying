#ifndef CORE_QUERY_QUERYTICKET_H
#define CORE_QUERY_QUERYTICKET_H

#include "net/nethelper.h"

class QueryTicket
{
    friend class NetHelper;

    QueryTicket(NetHelper &owner, SessionData &sessionData, ConfigData &configData);

    void leftTicketInit();
    void leftTicketInitReply(QNetworkReply *reply);
    void queryTicket();
    void queryTicketReply(QNetworkReply *reply);
    void queryStationTicket(const QString &staFromCode, const QString &staToCode);
    void queryStationTicketReply(QNetworkReply *reply);
    void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType);
    void queryTrainStopStationReply(QNetworkReply *reply);

    NetHelper &owner;
    SessionData &sessionData;
    ConfigData &configData;
};

#endif // CORE_QUERY_QUERYTICKET_H
