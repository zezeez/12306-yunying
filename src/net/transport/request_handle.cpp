#include "net/transport/request_handle.h"

#include <QNetworkReply>
#include <utility>

namespace net::http {

void RequestHandle::setActiveReply(QNetworkReply *reply)
{
    m_active = reply;
    if (m_hopWatcher && reply != nullptr) {
        m_hopWatcher(reply);
    }
}

void RequestHandle::setHopWatcher(std::function<void(QNetworkReply *)> watcher)
{
    m_hopWatcher = std::move(watcher);
}

QPointer<QNetworkReply> RequestHandle::activeReply() const
{
    return m_active;
}

void RequestHandle::clear()
{
    m_active.clear();
}

void RequestHandle::abortActive()
{
    if (!m_active.isNull()) {
        m_active->abort();
    }
}

} // namespace net::http
