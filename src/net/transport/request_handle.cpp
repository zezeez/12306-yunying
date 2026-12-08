#include "net/transport/request_handle.h"

#include <QNetworkReply>

namespace net::http {

void RequestHandle::setActiveReply(QNetworkReply *reply)
{
    m_active = reply;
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
