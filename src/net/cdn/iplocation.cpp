#include "net/cdn/iplocation.h"

#include "core/log/log_bus.h"
#include "net/common/protocolclient.h" // net::isOnNetworkThread 共享守卫

#include <QDateTime>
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

// #19：缓存有效期。成功结果 TTL 较长；失败/空结果短退避并指数增长，避免
// db-ip 限流或临时故障时每次打开设置页都重发整批、白等 3 秒超时。
constexpr qint64 kLocationCacheTtlMs = 30 * 60 * 1000;      // 成功：30 分钟
constexpr qint64 kLocationFailBackoffMs = 60 * 1000;        // 失败：起步 60 秒
constexpr qint64 kLocationFailBackoffMaxMs = 30 * 60 * 1000; // 失败：退避上限 30 分钟
constexpr int kLocationFailBackoffCap = 5;                  // 退避指数上限（2^5=32 倍）

} // namespace

QString parseIpLocation(const QByteArray &body)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return QString();
    }
    const QJsonObject obj = doc.object();
    // 这些局部变量保持非 const：末尾 return 时可隐式 move，避免多一次深拷贝。
    QString state = jsonString(obj, "stateProv");
    // db-ip 免费接口 v2 的字段是 city（见 https://db-ip.com/api/free.php）：
    // {"stateProv":"California","city":"Mountain View"}。旧实现误读 cityName
    // 导致城市恒为空；这里以 city 为准，cityName 仅作兼容回退。
    QString city = jsonString(obj, "city");
    if (city.isEmpty()) {
        city = jsonString(obj, "cityName");
    }
    QString country = jsonString(obj, "countryName");
    QString code = jsonString(obj, "countryCode");
    if (!state.isEmpty() && !city.isEmpty()) {
        return state + QStringLiteral(" - ") + city;
    }
    if (!city.isEmpty()) {
        return city;
    }
    if (!state.isEmpty()) {
        return state;
    }
    if (!country.isEmpty()) {
        return country;
    }
    return code;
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
        // 空结果（失败或 JSON 无字段）按失败退避，重置位置文本。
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
        if (!ip.isEmpty() && !unique.contains(ip)) {
            unique.append(ip);
        }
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
        const QUrl url(QString::fromLatin1(kIpLocationEndpoint) + ip);
        fetch(url, serial, ip);
    }
}

void IpLocationResolver::fetch(const QUrl &url, quint64 serial, const QString &ip)
{
    const QPointer<IpLocationResolver> self(this);
    if (m_fetcher) {
        m_fetcher(url, [self, serial, ip](const QByteArray &body, bool ok) {
            if (self) {
                self->onFetched(ip, serial, body, ok);
            }
        });
        return;
    }
    if (m_manager == nullptr) {
        onFetched(ip, serial, QByteArray(), false);
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_manager->get(request);
    if (reply == nullptr) {
        onFetched(ip, serial, QByteArray(), false);
        return;
    }
    m_replies.append(reply);

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(m_timeoutMs);
    m_timers.append(timer);
    // once 防止超时 abort 触发 finished 后同一 IP 被计数两次。
    const auto once = std::make_shared<bool>(false);
    QObject::connect(timer, &QTimer::timeout, this,
                     [self, reply, serial, ip, once]() {
                         if (!self || *once) {
                             return;
                         }
                         *once = true;
                         reply->abort();
                         self->onFetched(ip, serial, QByteArray(), false);
                     });
    QObject::connect(reply, &QNetworkReply::finished, this,
                     [self, reply, timer, serial, ip, once]() {
                         if (!self || *once) {
                             return;
                         }
                         *once = true;
                         timer->stop();
                         const QByteArray body = reply->readAll();
                         const bool ok = reply->error() == QNetworkReply::NoError;
                         self->onFetched(ip, serial, body, ok);
                     });
    timer->start();
}

void IpLocationResolver::onFetched(const QString &ip, quint64 serial,
                                   const QByteArray &body, bool ok)
{
    if (!m_active || !m_round.isCurrent(serial)) {
        return;
    }
    // 同一 IP 的重复/迟到回包只认第一次。
    if (m_locations.contains(ip)) {
        return;
    }
    // #19：成功与失败（含空结果）都写入缓存，成功 TTL / 失败退避，跨会话复用。
    const QString value = ok ? parseIpLocation(body) : QString();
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
