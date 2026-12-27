#include "net/cdn/iplocation.h"

#include "core/log/log_bus.h"
#include "net/common/protocolclient.h" // net::isOnNetworkThread 共享守卫

#include <QDateTime>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QTimer>

#include <memory>
#include <utility>

namespace net {
namespace cdn {
namespace {

QString jsonString(const QJsonObject &obj, const char *key)
{
    const QJsonValue value = obj.value(QString::fromLatin1(key));
    return value.isString() ? value.toString().trimmed() : QString();
}

// 三个接口统一输出「区域 - 城市 · 运营商」，缺字段时位置依次退化为城市、区域、
// 国家名、国家码；无运营商信息时只输出位置文本。
QString formatLocation(const QString &state, const QString &city,
                       const QString &country, const QString &code,
                       const QString &isp)
{
    QString text;
    if (!state.isEmpty() && !city.isEmpty()) {
        text = state + QStringLiteral(" - ") + city;
    } else if (!city.isEmpty()) {
        text = city;
    } else if (!state.isEmpty()) {
        text = state;
    } else if (!country.isEmpty()) {
        text = country;
    } else {
        text = code;
    }
    if (!text.isEmpty() && !isp.isEmpty()) {
        text += QStringLiteral(" · ") + isp;
    }
    return text;
}

// 运营商字段按 isp → org → as 依次取非空值；不同接口提供的字段粒度不同。
QString pickIsp(const QString &isp, const QString &org, const QString &as)
{
    if (!isp.isEmpty()) {
        return isp;
    }
    if (!org.isEmpty()) {
        return org;
    }
    return as;
}

QJsonObject parseObject(const QByteArray &body)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return QJsonObject();
    }
    return doc.object();
}

// #19：缓存有效期。成功结果 TTL 较长；失败/空结果短退避并指数增长，避免
// 多接口限流或临时故障时每次打开设置页都重发整批、白等超时。
constexpr qint64 kLocationCacheTtlMs = 30 * 60 * 1000;      // 成功：30 分钟
constexpr qint64 kLocationFailBackoffMs = 60 * 1000;        // 失败：起步 60 秒
constexpr qint64 kLocationFailBackoffMaxMs = 30 * 60 * 1000; // 失败：退避上限 30 分钟
constexpr int kLocationFailBackoffCap = 5;                  // 退避指数上限（2^5=32 倍）
constexpr int kFallbackTimeoutMs = 1500;                    // 备选接口单次超时上限
// L-19：单批 IP 数量上限：一次点击不应放大成数百并发请求与定时器。
constexpr int kMaxIpsPerBatch = 64;
// L-17：响应体上限：归属地响应只有几百字节，超过 64 KiB 一律丢弃，防止
// 被劫持的响应撑爆内存或塞进缓存。
constexpr int kMaxResponseBytes = 64 * 1024;

} // namespace

QString parseIpApiLocation(const QByteArray &body)
{
    const QJsonObject obj = parseObject(body);
    if (obj.isEmpty() || jsonString(obj, "status") != QLatin1String("success")) {
        return QString();
    }
    const QString state = jsonString(obj, "regionName");
    const QString city = jsonString(obj, "city");
    const QString country = jsonString(obj, "country");
    const QString isp = pickIsp(jsonString(obj, "isp"),
                                jsonString(obj, "org"),
                                jsonString(obj, "as"));
    return formatLocation(state, city, country, QString(), isp);
}

QString parseIpWhoIsLocation(const QByteArray &body)
{
    const QJsonObject obj = parseObject(body);
    const QJsonValue success = obj.value(QStringLiteral("success"));
    if (obj.isEmpty() || !success.isBool() || !success.toBool()) {
        return QString();
    }
    const QString state = jsonString(obj, "region");
    const QString city = jsonString(obj, "city");
    const QString country = jsonString(obj, "country");
    // ipwho.is 的运营商信息在 connection 子对象里：isp / org / as。
    const QJsonObject conn = obj.value(QStringLiteral("connection")).toObject();
    const QString isp = pickIsp(jsonString(conn, "isp"),
                                jsonString(conn, "org"),
                                jsonString(conn, "as"));
    return formatLocation(state, city, country, QString(), isp);
}

QString parseIpInfoLocation(const QByteArray &body)
{
    const QJsonObject obj = parseObject(body);
    if (obj.isEmpty()) {
        return QString();
    }
    const QString state = jsonString(obj, "region");
    const QString city = jsonString(obj, "city");
    const QString code = jsonString(obj, "country");
    // ipinfo.io 免费接口在 org 中给出 ASN 与运营商，如 "AS4134 CHINANET-BACKBONE"。
    const QString isp = jsonString(obj, "org");
    return formatLocation(state, city, QString(), code, isp);
}

bool IpLocationResolver::cachedLocation(const QString &ip, QString *value) const
{
    const auto it = m_cache.constFind(ip);
    if (it == m_cache.constEnd()) {
        return false;
    }
    const LocationCacheEntry &entry = it.value();
    const qint64 age = QDateTime::currentMSecsSinceEpoch() - entry.updatedMs;
    if (age < 0) {
        return false;
    }
    if (entry.failCount == 0) {
        // 成功结果：value 非空且在 TTL 内可复用。
        if (!entry.value.isEmpty() && age < kLocationCacheTtlMs) {
            if (value != nullptr) {
                *value = entry.value;
            }
            return true;
        }
        return false;
    }
    // 失败/空结果：退避窗口内直接复用空值，不再发请求。
    int shift = entry.failCount - 1;
    if (shift > kLocationFailBackoffCap) {
        shift = kLocationFailBackoffCap;
    }
    const qint64 backoff = qMin(kLocationFailBackoffMs * (qint64(1) << shift),
                                kLocationFailBackoffMaxMs);
    if (age < backoff) {
        if (value != nullptr) {
            value->clear();
        }
        return true;
    }
    return false;
}

void IpLocationResolver::rememberResult(const QString &ip, const QString &value)
{
    LocationCacheEntry &entry = m_cache[ip];
    entry.updatedMs = QDateTime::currentMSecsSinceEpoch();
    if (!value.isEmpty()) {
        entry.value = value;
        entry.failCount = 0;
    } else {
        // 空结果（全部接口失败或均无位置字段）按失败退避，重置位置文本。
        entry.value.clear();
        if (entry.failCount < kLocationFailBackoffCap + 1) {
            ++entry.failCount;
        }
    }
}

IpLocationResolver::IpLocationResolver(core::LogBus *log, Fetcher fetcher,
                                       int timeoutMs, QObject *parent)
    : QObject(parent)
    , m_log(log)
    , m_fetcher(std::move(fetcher))
    , m_timeoutMs(timeoutMs > 0 ? timeoutMs : 3000)
{
    if (!m_fetcher) {
        m_manager.reset(new QNetworkAccessManager(this));
    }
}

IpLocationResolver::~IpLocationResolver()
{
    cancel();
}

bool IpLocationResolver::requireNetworkThread(const char *entry) const
{
    if (net::isOnNetworkThread(this)) {
        return true;
    }
    // 与 DnsResolver 同：允许注入空 log 的单测路径，跨线程只记日志并拒绝。
    if (m_log != nullptr) {
        m_log->post(QStringLiteral("IpLocationResolver 入口 %1 被跨线程调用，已拒绝")
                        .arg(QString::fromLatin1(entry)));
    }
    return false;
}

void IpLocationResolver::start(const QStringList &ips, Result done)
{
    if (!requireNetworkThread("start")) {
        return;
    }
    cancel();
    m_done = std::move(done);
    m_active = true;
    const quint64 serial = m_round.begin();

    QStringList unique;
    for (const QString &raw : ips) {
        const QString ip = raw.trimmed();
        if (ip.isEmpty()) {
            continue;
        }
        // L-18：先用 QHostAddress 校验并规范化，非法/环回/未指定地址直接跳过，
        // 不把未经校验的文本拼进 URL（配置被改写时会带出畸形查询）。
        QHostAddress address;
        if (!address.setAddress(ip) || address.isNull() || address.isLoopback()
            || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6) {
            continue;
        }
        const QString normalized = address.toString();
        if (!unique.contains(normalized)) {
            unique.append(normalized);
        }
    }
    // L-19：单批 IP 数量上限——一次点击不应放大成数百并发请求。
    if (unique.size() > kMaxIpsPerBatch) {
        unique = unique.mid(0, kMaxIpsPerBatch);
    }

    // #19：命中缓存的 IP 直接复用（成功 TTL / 失败退避），不再发请求、不再白等超时。
    // 只有未命中的 IP 才进入本轮网络查询；缓存命中项先写进结果集一并回调。
    QStringList toFetch;
    for (const QString &ip : unique) {
        QString cached;
        if (cachedLocation(ip, &cached)) {
            m_locations.insert(ip, cached);
        } else {
            toFetch.append(ip);
        }
    }

    m_pending = static_cast<int>(toFetch.size());
    if (m_pending == 0) {
        finalizeRound();
        return;
    }
    for (const QString &ip : toFetch) {
        fetch(ip, serial, 0);
    }
}

void IpLocationResolver::fetch(const QString &ip, quint64 serial, int provider)
{
    const QList<IpLocationEndpoint> &endpoints = ipLocationEndpoints();
    if (provider < 0 || provider >= endpoints.size()) {
        onFetched(ip, serial, provider, QByteArray(), false);
        return;
    }
    const IpLocationEndpoint &endpoint = endpoints.at(provider);
    const QUrl url(endpoint.urlPrefix + ip + endpoint.urlSuffix);
    const int timeoutMs = provider == 0 ? m_timeoutMs : qMin(m_timeoutMs, kFallbackTimeoutMs);
    const QPointer<IpLocationResolver> self(this);
    if (m_fetcher) {
        m_fetcher(url, [self, serial, ip, provider](const QByteArray &body, bool ok) {
            if (self) {
                self->onFetched(ip, serial, provider, body, ok);
            }
        });
        return;
    }
    if (m_manager == nullptr) {
        onFetched(ip, serial, provider, QByteArray(), false);
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_manager->get(request);
    if (reply == nullptr) {
        onFetched(ip, serial, provider, QByteArray(), false);
        return;
    }
    m_replies.append(reply);

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(timeoutMs);
    m_timers.append(timer);
    // once 防止超时 abort 触发 finished 后同一 IP 被计数两次。
    const auto once = std::make_shared<bool>(false);
    QObject::connect(timer, &QTimer::timeout, this,
                     [self, reply, serial, ip, provider, once]() {
                         if (!self || *once) {
                             return;
                         }
                         *once = true;
                         reply->abort();
                         self->onFetched(ip, serial, provider, QByteArray(), false);
                     });
    QObject::connect(reply, &QNetworkReply::finished, this,
                     [self, reply, timer, serial, ip, provider, once]() {
                         if (!self || *once) {
                             return;
                         }
                         *once = true;
                         timer->stop();
                         const QByteArray body = reply->readAll();
                         const bool ok = reply->error() == QNetworkReply::NoError
                             && body.size() <= kMaxResponseBytes;
                         self->onFetched(ip, serial, provider, ok ? body : QByteArray(), ok);
                     });
    timer->start();
}

void IpLocationResolver::onFetched(const QString &ip, quint64 serial, int provider,
                                   const QByteArray &body, bool ok)
{
    if (!m_active || !m_round.isCurrent(serial)) {
        return;
    }
    // 同一 IP 的重复/迟到回包只认第一次。
    if (m_locations.contains(ip)) {
        return;
    }
    const QList<IpLocationEndpoint> &endpoints = ipLocationEndpoints();
    const bool hasParser = provider >= 0 && provider < endpoints.size()
        && endpoints.at(provider).parse != nullptr;
    const QString value = ok && hasParser ? endpoints.at(provider).parse(body) : QString();
    if (value.isEmpty() && provider + 1 < endpoints.size()) {
        // 无应答、HTTP/网络出错或返回空位置时，请求下一接口；m_pending 不递减，
        // 直到取得位置或回退链耗尽才收口该 IP。
        if (m_log != nullptr) {
            m_log->post(QStringLiteral("CDN IP 地理位置查询回退：%1 第 %2 接口无有效位置")
                            .arg(ip).arg(provider + 1));
        }
        fetch(ip, serial, provider + 1);
        return;
    }
    // #19：成功与失败（含空结果）都写入缓存，成功 TTL / 失败退避，跨会话复用。
    rememberResult(ip, value);
    m_locations.insert(ip, value);
    if (--m_pending <= 0) {
        finalizeRound();
    }
}

void IpLocationResolver::finalizeRound()
{
    if (!m_active) {
        return;
    }
    m_active = false;
    m_pending = 0;
    clearRequests();
    Result done = std::move(m_done);
    m_done = {};
    QMap<QString, QString> locations = m_locations;
    m_locations.clear();
    if (m_log != nullptr) {
        m_log->post(QStringLiteral("CDN IP 地理位置查询完成：%1 条")
                        .arg(locations.size()));
    }
    if (done) {
        done(locations);
    }
}

void IpLocationResolver::clearRequests()
{
    for (QPointer<QNetworkReply> &reply : m_replies) {
        if (!reply) {
            continue;
        }
        QObject::disconnect(reply, nullptr, nullptr, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    m_replies.clear();
    for (QPointer<QTimer> &timer : m_timers) {
        if (!timer) {
            continue;
        }
        timer->stop();
        timer->deleteLater();
    }
    m_timers.clear();
}

void IpLocationResolver::cancel()
{
    m_round.invalidate();
    m_active = false;
    m_pending = 0;
    m_locations.clear();
    m_done = {};
    clearRequests();
}

} // namespace cdn
} // namespace net
