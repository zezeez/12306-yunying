#ifndef NET_QUERY_QUERYTICKET_H
#define NET_QUERY_QUERYTICKET_H

#include <QObject>
#include "core/data/appconfig.h"
#include "core/protocol/ticketqueryresult.h"
#include "net/nethelper.h"
#include "core/domain/station_directory.h"
#include "core/domain/data_types.h"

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
    // 车站目录由界面解析后交给这里落库；界面只按名字查码，不再持有 SessionData。
    void installStationDirectory(const StationDirectory &dir);
    QString stationCode(const QString &stationName) const;
    // 乘车人列表的只读视图（P2 起改为快照推送）。
    const QVector<PassengerInfo> &passengers() const;
    // 起售时间：单站 / 全量缓存。
    void queryScName(const QString &staCode);
    void queryAllCacheSaleTime();
    // 临客时刻。
    void queryLcTime(const QString &staCode, const QString &date);
    bool queryFrozenTrain(const QString &trainDesc);

private:
    QueryTicket(NetHelper &owner, SessionData &sessionData);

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
    // 配置只读：查票读的是当前已发布的快照，不持有界面线程的活对象。
    // 返回 shared_ptr 而不是引用：连续两次取快照可能拿到不同对象，引用会悬空。
    AppConfig::ConfigSnapshot config() const;

signals:
    void ticketQueryResultReceived(const core::TicketQueryResult &result);
    void stopStationDataReceived(const QVariantMap &data);
    void passengerDialogHideRequested();
    // 乘车人全量快照：界面据此拼选择上下文，不再读 SessionData。
    void passengersSnapshotReady(const QVector<PassengerInfo> &passengers);
    void passengerListsUpdated(const QStringList &selected,
                               const QStringList &unselected);
    void saleTimeDataReceived(const QVariantMap &data);
    void allSaleTimeDataReceived(const QVariantMap &data);
    void lcTimeDataReceived(const QVariantMap &data);
};

#endif // NET_QUERY_QUERYTICKET_H
