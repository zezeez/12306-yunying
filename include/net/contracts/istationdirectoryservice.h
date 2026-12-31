#ifndef NET_ISTATIONDIRECTORYSERVICE_H
#define NET_ISTATIONDIRECTORYSERVICE_H

#include <QObject>

#include "core/domain/station_directory.h"

// 车站目录子域对内的唯一接口：把已解析的站名目录装入网络侧会话站码表。
//
// 从 IQueryService 拆出的第二个子域：站名目录的生命周期（下载、解析、装表）
// 与余票查询无关，独立成接口后实现只依赖 SessionData 的站码表。
// 注意：目录的来源（下载与解析）仍由支撑域 ISupportService 负责，本接口只做装载；
// 界面侧不直接调用它，由组合根在 stationNamesReceived 时转交。
//
// 线程契约：installStationDirectory 只能在网络线程执行（组合根在网络线程回调里调用）。
class IStationDirectoryService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~IStationDirectoryService() override = default;

    // 把目录逐条写入会话站码表（站名 → 电报码）。网络线程入口。
    virtual void installStationDirectory(const StationDirectory &dir) = 0;
};

#endif // NET_ISTATIONDIRECTORYSERVICE_H
