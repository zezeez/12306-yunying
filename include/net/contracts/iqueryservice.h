#ifndef NET_IQUERYSERVICE_H
#define NET_IQUERYSERVICE_H

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include "net/common/querytype.h"
#include "core/domain/passenger.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_identify_key.h"
#include "core/protocol/saletime.h"
#include "core/protocol/stopstation.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/selection/analysis_batch.h"

// 查票域对界面的唯一接口：余票/车站票/经停站/乘车人/起售时间/临客时刻的入口，
// 以及查询结果、乘车人快照等回调信号。
//
// 界面只认识这个类，不认识 QueryTicket；QueryTicket 继承它并 emit 这些信号。
//
// 载荷一律是 core 里的值类型：协议回包在 net 层就解包成有名字的字段，
// 界面不再自己摸字符串键。
class IQueryService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IQueryService() override = default;

    virtual void leftTicketInit() = 0;
    // input 是界面在发起查询时冻结的分析输入（选择、配置与代次）；
    // 车次行由 net 在同一次回包里补齐，分析与回包一次完成。
    virtual void queryTicket(const core::analysis::AnalysisRequest &input) = 0;
    virtual void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType) = 0;
    virtual void getPassengerInfo() = 0;
    virtual void installStationDirectory(const StationDirectory &dir) = 0;
    virtual QString stationCode(const QString &stationName) const = 0;
    virtual const QVector<PassengerInfo> &passengers() const = 0;
    virtual void queryScName(const QString &staCode) = 0;
    virtual void queryAllCacheSaleTime() = 0;
    virtual void queryLcTime(const QString &staCode, const QString &date) = 0;
    virtual bool queryFrozenTrain(const core::TrainIdentifyKey &trainKey) = 0;
    // 经停/中间站查询的重启入口：界面只表达「用这组选择重新开始」，
    // 具体由谁执行（MidTrainQuery）由组合根接线，查票域不认识它。
    virtual void restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                        const QMap<QString, QString> &trainNoMap,
                                        const QList<QString> &selectedSeatType,
                                        int passengerCount) = 0;

signals:
    // 回包解析后随即完成分析，一份值对象交给界面：原始结果、可预订行与分析事实。
    void ticketAnalysisReady(const core::analysis::TicketQueryAnalysis &analysis);
    // 经停站表已就绪。
    void stopStationResultReceived(const core::StopStationTable &table);
    void passengersSnapshotReady(const QVector<PassengerInfo> &passengers);
    void passengerListsUpdated(const QStringList &selected, const QStringList &unselected);
    // 起售车站查询结果（车站代码 → 站名）。
    void saleTimeStationsReceived(const core::SaleTimeStations &stations);
    // 全站缓存起售时刻。
    void saleTimeCatalogReceived(const core::SaleTimeCatalog &catalog);
    // 同城换乘时刻表。
    void relayTimeListReceived(const core::RelayTimeList &relays);
    // 查票过程发现登录态已失效：事实，是否停抓票、要不要收起乘车人窗口由 app 层决定。
    void sessionExpired();
    // 服务端下发的提示文本，界面自行决定展示方式。
    void infoMessage(const QString &message);
    void frozenTrainChanged(const core::TrainIdentifyKey &trainKey, bool frozen);
};

#endif // NET_IQUERYSERVICE_H
