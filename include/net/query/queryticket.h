#ifndef NET_QUERY_QUERYTICKET_H
#define NET_QUERY_QUERYTICKET_H

#include <QObject>
#include "core/data/appconfig.h"
#include "core/protocol/ticketqueryresult.h"
#include "net/nethelper.h"
#include "net/iqueryservice.h"
#include "core/domain/station_directory.h"
#include "core/domain/data_types.h"

// 查票域：余票查询、车站票、经停站、乘车人、起售/临客时刻、冻结车次。
// 只有 NetHelper 需要构造它；对外入口都是 public，界面经 NetHelper::query() 调用。
class QueryTicket : public IQueryService
{
    Q_OBJECT
    friend class NetHelper;

public:
    void leftTicketInit() override;
    void queryTicket() override;
    void queryStationTicket(const QString &staFromCode, const QString &staToCode) override;
    void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType) override;
    // 乘车人列表：登录后、下单前各拉一次。
    void getPassengerInfo() override;
    // 车站目录由界面解析后交给这里落库；界面只按名字查码，不再持有 SessionData。
    void installStationDirectory(const StationDirectory &dir) override;
    QString stationCode(const QString &stationName) const override;
    // 乘车人列表的只读视图（P2 起改为快照推送）。
    const QVector<PassengerInfo> &passengers() const override;
    // 起售时间：单站 / 全量缓存。
    void queryScName(const QString &staCode) override;
    void queryAllCacheSaleTime() override;
    // 临客时刻。
    void queryLcTime(const QString &staCode, const QString &date) override;
    bool queryFrozenTrain(const QString &trainDesc) override;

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

    // 余票轮询的单飞标记：上一次查询没回来之前不再发新请求。
    // 抓票定时器的间隔可能短于一次慢请求，旧结果乱序回来会覆盖新结果。
    bool m_ticketQueryInFlight = false;
};

#endif // NET_QUERY_QUERYTICKET_H
