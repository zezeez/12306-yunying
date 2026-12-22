#ifndef NET_CDN_IPLOCATION_H
#define NET_CDN_IPLOCATION_H

#include <QByteArray>
#include <QHash>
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

// 公共 IP 地理位置查询端点：实际 URL 为 endpoint + IP。
inline const char kIpLocationEndpoint[] = "http://api.db-ip.com/v2/free/";

// 纯函数：从 db-ip 的 JSON 正文里提取可展示的位置文本。
// 免费接口 v2 字段为 city（非 cityName）；优先「stateProv - city」，缺字段时
// 依次退化为城市、州/省、国家名、国家码；JSON 非法或全部字段缺失时返回空串。
QString parseIpLocation(const QByteArray &body);

// 位置查询缓存项：value 为空表示失败/空结果（负缓存），failCount 用于退避。
struct LocationCacheEntry
{
    QString value;
    qint64 updatedMs = 0;
    int failCount = 0;
};

// 网络线程持有的 IP 地理位置查询器：一批 DNS 结果进来后并发查询 db-ip，
// 按 IP 回调位置文本。生产路径用自带 QNetworkAccessManager；单测可注入 Fetcher。
//
// 契约：
//   - start() 作废旧代次；迟到回包按 RoundToken 过滤；
//   - 每台 IP 一次查询，3 秒硬超时；失败回空串，不阻塞整批结果；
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
    void fetch(const QUrl &url, quint64 serial, const QString &ip);
    void onFetched(const QString &ip, quint64 serial, const QByteArray &body, bool ok);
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
