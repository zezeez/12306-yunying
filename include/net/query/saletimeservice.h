#ifndef NET_QUERY_SALETIMESERVICE_H
#define NET_QUERY_SALETIMESERVICE_H

#include <QObject>

#include "core/flow/request_token.h"
#include "net/common/protocolclient.h"
#include "net/contracts/isaletimeservice.h"

class QNetworkReply;

namespace net {

// 起售时间/同城换乘时刻子域的独立实现：三条查询链路各自持有独立代次令牌
// （RoundToken），快速切换车站时旧回包到达即丢弃。构造线程即所属（网络）线程。
class SaleTimeService : public ISaleTimeService, public net::ProtocolClient
{
    Q_OBJECT
public:
    SaleTimeService(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                    QObject *parent = nullptr);

    void queryScName(const QString &staCode, quint64 generation) override;
    void queryAllCacheSaleTime(quint64 generation) override;
    void queryLcTime(const QString &staCode, const QString &date,
                     quint64 generation) override;

private:
    bool requireNetworkThread(const char *entry) const;
    void queryScNameReply(QNetworkReply *reply, quint64 serial, quint64 generation);
    void queryAllCacheSaleTimeReply(QNetworkReply *reply, quint64 serial, quint64 generation);
    void queryLcTimeReply(QNetworkReply *reply, quint64 serial, quint64 generation);

    // 三条链路独立代次，互不误伤在途回包。
    core::flow::RoundToken m_saleTimeStations;
    core::flow::RoundToken m_saleTimeCatalog;
    core::flow::RoundToken m_relayTime;
};

} // namespace net

#endif // NET_QUERY_SALETIMESERVICE_H
