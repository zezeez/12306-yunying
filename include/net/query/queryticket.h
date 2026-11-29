#ifndef CORE_QUERY_QUERYTICKET_H
#define CORE_QUERY_QUERYTICKET_H

#include <QObject>
#include "net/nethelper.h"

// 查票域：余票查询、车站票、经停站、乘车人、起售/临客时刻、冻结车次。
// 只有 NetHelper 需要构造它；对外入口都是 public，界面经 NetHelper::query() 调用。
class QueryTicket : public QObject
{
    Q_OBJECT
    friend class NetHelper;

public:
    void leftTicketInit();
    void queryTicket();
    void queryStationTicket(const QString &staFromCode, const QString &staToCode);
    void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType);
    // 乘车人列表：登录后、下单前各拉一次。
    void getPassengerInfo();
    // 起售时间：单站 / 全量缓存。
    void queryScName(const QString &staCode);
    void queryAllCacheSaleTime();
    // 临客时刻。
    void queryLcTime(const QString &staCode, const QString &date);
    bool queryFrozenTrain(const QString &trainDesc);

private:
    QueryTicket(NetHelper &owner, SessionData &sessionData, ConfigData &configData);

    void leftTicketInitReply(QNetworkReply *reply);
    void queryTicketReply(QNetworkReply *reply);
    void queryStationTicketReply(QNetworkReply *reply);
    void queryTrainStopStationReply(QNetworkReply *reply);
    void getPassengerInfoReply(QNetworkReply *reply);
    void queryScNameReply(QNetworkReply *reply);
    void queryAllCacheSaleTimeReply(QNetworkReply *reply);
    void queryLcTimeReply(QNetworkReply *reply);

    NetHelper &owner;
    SessionData &sessionData;
    ConfigData &configData;

signals:
    void ticketDataReceived(const QVariantMap &data);
    void stopStationDataReceived(const QVariantMap &data);
    void passengerDialogHideRequested();
    void passengerListsUpdated(const QStringList &selected,
                               const QStringList &unselected);
    void saleTimeDataReceived(const QVariantMap &data);
    void allSaleTimeDataReceived(const QVariantMap &data);
    void lcTimeDataReceived(const QVariantMap &data);
};

#endif // CORE_QUERY_QUERYTICKET_H
