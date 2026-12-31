#ifndef NET_ISALETIMESERVICE_H
#define NET_ISALETIMESERVICE_H

#include <QObject>
#include <QString>

#include "core/protocol/saletime.h"

// 起售时间/同城换乘时刻子域对界面的唯一接口。
//
// 从 IQueryService 拆出的第三个子域：起售车站、全量缓存起售时刻、临客/同城
// 换乘时刻三条查询链路只读不写查票主状态，各有独立代次（迟到回包按代次丢弃），
// 与余票查询的变化原因无关。
//
// 线程契约：三个命令入口只能在网络线程执行，界面经 NetworkExecutor::post() 投递；
// 四条结果信号在网络线程 emit，载荷是 core 值类型并携带界面代次。
class ISaleTimeService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~ISaleTimeService() override = default;

    // 起售车站查询（车站代码 → 站名），携带界面代次。
    virtual void queryScName(const QString &staCode, quint64 generation) = 0;
    // 全站缓存起售时刻。
    virtual void queryAllCacheSaleTime(quint64 generation) = 0;
    // 同城换乘（临客）时刻表。
    virtual void queryLcTime(const QString &staCode, const QString &date,
                             quint64 generation) = 0;

signals:
    void saleTimeStationsReceived(quint64 generation, const core::SaleTimeStations &stations);
    void saleTimeCatalogReceived(quint64 generation, const core::SaleTimeCatalog &catalog);
    void relayTimeListReceived(quint64 generation, const core::RelayTimeList &relays);
    // 三条链路任一环节失败或超时都发一次。
    void saleTimeQueryFailed(quint64 generation, const QString &reason);
};

#endif // NET_ISALETIMESERVICE_H
