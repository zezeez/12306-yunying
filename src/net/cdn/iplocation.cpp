#include "net/cdn/iplocation.h"

#include "core/log/log_bus.h"
#include "net/common/protocolclient.h" // net::isOnNetworkThread 共享守卫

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
    m_pending = static_cast<int>(unique.size());
    if (m_pending == 0) {
        finalizeRound();
        return;
    }
    for (const QString &ip : unique) {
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
    m_locations.insert(ip, ok ? parseIpLocation(body) : QString());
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
