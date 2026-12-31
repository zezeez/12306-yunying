#ifndef NET_QUERY_STATIONDIRECTORYSERVICE_H
#define NET_QUERY_STATIONDIRECTORYSERVICE_H

#include <QObject>

#include "net/contracts/istationdirectoryservice.h"

namespace core { class LogBus; }

class SessionData;

namespace net {

// 车站目录子域的独立实现：只负责把目录装进 SessionData 的站码表。
// 构造线程即所属（网络）线程。
class StationDirectoryService : public IStationDirectoryService
{
    Q_OBJECT
public:
    StationDirectoryService(SessionData &session, core::LogBus &log, QObject *parent = nullptr);

    void installStationDirectory(const StationDirectory &dir) override;

private:
    bool requireNetworkThread(const char *entry) const;

    SessionData &m_session;
    core::LogBus &m_log;
};

} // namespace net

#endif // NET_QUERY_STATIONDIRECTORYSERVICE_H
