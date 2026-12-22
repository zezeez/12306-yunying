#ifndef NET_CONTRACTS_ICDNOPERATIONS_H
#define NET_CONTRACTS_ICDNOPERATIONS_H

#include <QMap>
#include <QString>
#include <QStringList>
#include <functional>

#include "net/contracts/cdn_dns_regions.h"

namespace net {

// CDN / 匿名会话相关操作的窄接口。
//
// app 层的 CdnFacade 只持有这个接口和 NetworkExecutor，不认识 NetworkStack
// 实体（分层门禁：app 只能包含 net 契约头）。所有方法都必须在网络线程执行，
// 由 CdnFacade 经 executor 投递，并在投递前后各检查一次存活令牌。
class ICdnOperations
{
public:
    virtual ~ICdnOperations() = default;

    virtual void establishAnonymousSession(bool anonymousQuery) = 0;
    virtual void applyCdnConfig(bool enabled, int port, const QString &ipText) = 0;
    virtual void testCdnNodes(const QString &ipText,
                              std::function<void(QStringList, QStringList)> done) = 0;
    virtual void cancelCdnTests() = 0;
    // query 描述 HTTPDNS 或 UDP 直连两种查询模式，由 cdn_dns_regions.h 换算。
    virtual void resolveCdnAddresses(std::function<void(QStringList)> done,
                                     const CdnDnsQuery &query = {}) = 0;
    virtual void cancelCdnDnsResolve() = 0;
    virtual void resolveIpLocations(
        const QStringList &ips,
        std::function<void(const QMap<QString, QString> &)> done) = 0;
    virtual void cancelIpLocationResolve() = 0;
};

} // namespace net

#endif // NET_CONTRACTS_ICDNOPERATIONS_H
