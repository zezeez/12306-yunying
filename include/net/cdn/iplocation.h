#ifndef NET_CDN_IPLOCATION_H
#define NET_CDN_IPLOCATION_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMap>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <memory>

#include "core/flow/request_token.h"

class QNetworkAccessManager;

namespace core { class LogBus; }

namespace net {
namespace cdn {

// 各接口解析器：各自识别 provider 的 JSON 字段，统一输出「区域 - 城市 · 运营商」文本；
// 位置优先「区域 - 城市」，缺字段时依次退化为城市、区域、国家名、国家码；
// 运营商取 isp / org / as，无运营商时只输出位置文本。
// 接口显式报错（如 ip-api 的 status != success、ipwho.is 的 success != true）
// 或位置字段全缺时返回空串，触发下一接口回退。
QString parseIpApiLocation(const QByteArray &body);
QString parseIpWhoIsLocation(const QByteArray &body);
QString parseIpInfoLocation(const QByteArray &body);

// 单个地理位置查询接口：URL = urlPrefix + IP + urlSuffix。
struct IpLocationEndpoint
{
    QString urlPrefix;
    QString urlSuffix;
    QString (*parse)(const QByteArray &body) = nullptr;
};

// 按优先级排列的回退链：ipwho.is → ipinfo.io → ip-api。
// L-17：首选改为 HTTPS 接口——同一 Wi-Fi/透明代理可以篡改明文 HTTP 的归属地
// 响应并污染 30 分钟缓存；ip-api 降为最后兜底（仍是明文，仅在前两者都失败时用）。
// 不再使用 db-ip 免费接口（不提供运营商字段且额度易耗尽）。
inline const QList<IpLocationEndpoint> &ipLocationEndpoints()
{
    static const QList<IpLocationEndpoint> endpoints = {
        { QStringLiteral("https://ipwho.is/"), QString(), &parseIpWhoIsLocation },
        { QStringLiteral("https://ipinfo.io/"), QStringLiteral("/json"),
          &parseIpInfoLocation },
        { QStringLiteral("http://ip-api.com/json/"),
          QStringLiteral("?fields=status,message,country,regionName,city,isp,org,as"),
          &parseIpApiLocation },
    };
    return endpoints;
}

// 位置查询缓存项：value 为空表示失败/空结果（负缓存），failCount 用于退避。
struct LocationCacheEntry
{
    QString value;
    qint64 updatedMs = 0;
    int failCount = 0;
};

// 网络线程持有的 IP 地理位置查询器：一批 DNS 结果进来后并发查询，按 IP 回调
// 位置文本。生产路径用自带 QNetworkAccessManager；单测可注入 Fetcher。
//
// 契约：
//   - start() 作废旧代次；迟到回包按 RoundToken 过滤；
//   - 每台 IP 按 ipLocationEndpoints() 顺序查询，任一接口无应答、出错或解析为空
//     时请求下一接口，直到取得非空位置或全部接口失败；
//   - 每台 IP 单次接口请求 3 秒硬超时（备选接口不超过 1.5 秒），全部失败回空串，
//     不阻塞整批结果；
//   - 成功结果带 TTL 缓存，失败/空结果按退避做负缓存；缓存命中项不再发请求；
//   - cancel()/析构后不再回调（缓存保留，跨会话复用）；查询与回调都在创建它的线程执行。
class IpLocationResolver : public QObject
{
    Q_OBJECT
public:
    using Result = std::function<void(const QMap<QString, QString> &locations)>;
    using Fetcher = std::function<void(const QUrl &url,
                                       std::function<void(QByteArray body, bool ok)> done)>;

    explicit IpLocationResolver(core::LogBus *log = nullptr, Fetcher fetcher = {},
                                int timeoutMs = 3000, QObject *parent = nullptr);
    ~IpLocationResolver() override;

    IpLocationResolver(const IpLocationResolver &) = delete;
    IpLocationResolver &operator=(const IpLocationResolver &) = delete;

    void start(const QStringList &ips, Result done);
    void cancel();

private:
    bool requireNetworkThread(const char *entry) const;
    // 缓存是否仍可复用：成功项看 TTL，失败项看退避窗口。返回缓存文本（可能为空）。
    bool cachedLocation(const QString &ip, QString *value) const;
    void rememberResult(const QString &ip, const QString &value);
    void fetch(const QString &ip, quint64 serial, int provider);
    void onFetched(const QString &ip, quint64 serial, int provider,
                   const QByteArray &body, bool ok);
    void finalizeRound();
    void clearRequests();

    core::LogBus *m_log = nullptr;
    Fetcher m_fetcher;
    int m_timeoutMs = 3000;
    std::unique_ptr<QNetworkAccessManager> m_manager;
    QList<QPointer<QNetworkReply>> m_replies;
    QList<QPointer<QTimer>> m_timers;
    core::flow::RoundToken m_round;
    bool m_active = false;
    int m_pending = 0;
    QMap<QString, QString> m_locations;
    // 跨会话缓存：成功 TTL / 失败退避。cancel() 不清它，只在析构时随对象消失。
    QHash<QString, LocationCacheEntry> m_cache;
    Result m_done;
};

} // namespace cdn
} // namespace net

#endif // NET_CDN_IPLOCATION_H
