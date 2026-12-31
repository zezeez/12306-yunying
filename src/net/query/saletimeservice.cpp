#include "net/query/saletimeservice.h"

#include <QNetworkReply>
#include <QUrl>
#include <QVariantMap>

#include "core/domain/literals.h"
#include "net/common/endpoints.h"
#include "net/transport/httptransport.h"

using net::http::HttpRequest;

namespace net {

SaleTimeService::SaleTimeService(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                                 QObject *parent)
    : ISaleTimeService(parent)
    , net::ProtocolClient(http, metrics, log)
{
}

bool SaleTimeService::requireNetworkThread(const char *entry) const
{
    return net::requireNetworkThread(this, entry, "SaleTimeService", logBus());
}

void SaleTimeService::queryScName(const QString &staCode, quint64 generation)
{
    if (!requireNetworkThread("queryScName")) {
        return;
    }

    QUrl url(_(QUERYSCNAME));
    ReqParam param;
    param.put(_("station_telecode"), staCode);
    const quint64 serial = m_saleTimeStations.begin();
    http().send(HttpRequest::post(url, param),
                [this, serial, generation](QNetworkReply *reply_) {
                    queryScNameReply(reply_, serial, generation);
                });
}

void SaleTimeService::queryScNameReply(QNetworkReply *reply, quint64 serial, quint64 generation)
{
    if (!m_saleTimeStations.isCurrent(serial)) {
        return;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        emit saleTimeQueryFailed(generation, _("起售车站查询失败：") + replyCheck.detail);
        return;
    }
    emit saleTimeStationsReceived(generation, core::SaleTimeStations::parse(varMap));
}

void SaleTimeService::queryAllCacheSaleTime(quint64 generation)
{
    if (!requireNetworkThread("queryAllCacheSaleTime")) {
        return;
    }

    QUrl url(_(QUERYALLCACHESALETIME));
    ReqParam param;
    const quint64 serial = m_saleTimeCatalog.begin();
    http().send(HttpRequest::post(url, param),
                [this, serial, generation](QNetworkReply *reply_) {
                    queryAllCacheSaleTimeReply(reply_, serial, generation);
                });
}

void SaleTimeService::queryAllCacheSaleTimeReply(QNetworkReply *reply, quint64 serial,
                                                 quint64 generation)
{
    if (!m_saleTimeCatalog.isCurrent(serial)) {
        return;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        emit saleTimeQueryFailed(generation, _("起售时间查询失败：") + replyCheck.detail);
        return;
    }
    emit saleTimeCatalogReceived(generation, core::SaleTimeCatalog::parse(varMap));
}

void SaleTimeService::queryLcTime(const QString &staCode, const QString &date, quint64 generation)
{
    if (!requireNetworkThread("queryLcTime")) {
        return;
    }

    QUrl url(_(QUERYLCTIME));
    ReqParam param;
    param.put(_("from_station_telecode"), staCode);
    param.put(_("trainDate"), date);
    const quint64 serial = m_relayTime.begin();
    http().send(HttpRequest::post(url, param),
                [this, serial, generation](QNetworkReply *reply_) {
                    queryLcTimeReply(reply_, serial, generation);
                });
}

void SaleTimeService::queryLcTimeReply(QNetworkReply *reply, quint64 serial, quint64 generation)
{
    if (!m_relayTime.isCurrent(serial)) {
        return;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        emit saleTimeQueryFailed(generation, _("同城换乘时间查询失败：") + replyCheck.detail);
        return;
    }
    // 同城换乘时刻表在 net 层解包：界面不再自己取 from/to/relay_time 三个键。
    emit relayTimeListReceived(generation, core::RelayTimeList::parse(varMap));
}

} // namespace net
