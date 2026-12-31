#include "net/query/stationdirectoryservice.h"

#include "core/session/sessiondata.h"
#include "net/common/protocolclient.h"

namespace net {

StationDirectoryService::StationDirectoryService(SessionData &session, core::LogBus &log,
                                                 QObject *parent)
    : IStationDirectoryService(parent)
    , m_session(session)
    , m_log(log)
{
}

bool StationDirectoryService::requireNetworkThread(const char *entry) const
{
    return net::requireNetworkThread(this, entry, "StationDirectoryService", m_log);
}

void StationDirectoryService::installStationDirectory(const StationDirectory &dir)
{
    if (!requireNetworkThread("installStationDirectory")) {
        return;
    }
    for (const StationEntry &entry : dir.entries) {
        m_session.setStationCode(entry.name, entry.code);
    }
}

} // namespace net
