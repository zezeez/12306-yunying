#include "core/config/config_service.h"

#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/domain/query_date.h"
#include "core/domain/smtp_directory.h"

#include <utility>

namespace core {

ConfigService::ConfigService(bool syncModel)
    : m_store(syncModel)
    , m_syncModel(syncModel)
{
}

QVariant ConfigService::value(const QString &key, const QVariant &fallback) const
{
    return m_store.value(key, fallback);
}

void ConfigService::setValue(const QString &key, const QVariant &value)
{
    m_store.setValue(key, value);
    notifyWritten();
}

void ConfigService::remove(const QString &key)
{
    m_store.remove(key);
    notifyWritten();
}


bool ConfigService::clearAll()
{
    if (!m_store.clearAll()) {
        return false;
    }
    // 清除后立刻发布新快照并整份收口：活模型已全为默认值，这次提交只删盘不写回旧值；
    // 网络线程与设置页也不会再拿到清除前的配置快照。
    if (m_syncModel && AppConfig::instanceExists()) {
        AppConfig::instance().commitNow();
    }
    notifyWritten();
    return true;
}
bool ConfigService::contains(const QString &key) const
{
    return m_store.contains(key);
}

void ConfigService::setWriteObserver(WriteObserver observer)
{
    m_writeObserver = std::move(observer);
}

void ConfigService::notifyWritten()
{
    if (m_writeObserver) {
        m_writeObserver();
    }
}

LoginCredentials ConfigService::credentials() const
{
    LoginCredentials result;
    result.userName = m_store.value(kLoginUsername, QString()).toString();
    result.password = m_store.value(kLoginPasswd, QString()).toString();
    return result;
}

void ConfigService::setCredentials(const LoginCredentials &credentials)
{
    m_store.setValue(kLoginUsername, credentials.userName);
    // 秘密字段的加密发生在 ConfigStore，这里只保证传下去的是原样密码。
    m_store.setValue(kLoginPasswd, credentials.password);
    notifyWritten();
}

TimeWindow ConfigService::trainTimeWindow() const
{
    return normalizeTimeWindow(m_store.value(kTrainBeginHour, 8).toInt(),
                               m_store.value(kTrainBeginMinute, 0).toInt(),
                               m_store.value(kTrainEndHour, 12).toInt(),
                               m_store.value(kTrainEndMinute, 0).toInt());
}

void ConfigService::setTrainTimeWindow(const TimeWindow &window)
{
    const TimeWindow normalized = normalizeTimeWindow(window.beginHour, window.beginMinute,
                                                      window.endHour, window.endMinute);
    m_store.setValue(kTrainBeginHour, normalized.beginHour);
    m_store.setValue(kTrainBeginMinute, normalized.beginMinute);
    m_store.setValue(kTrainEndHour, normalized.endHour);
    m_store.setValue(kTrainEndMinute, normalized.endMinute);
    notifyWritten();
}

QString ConfigService::smtpServerForDomain(const QString &domain) const
{
    return core::smtpServerForDomain(domain);
}

void ConfigService::setSmtpServerForDomain(const QString &domain)
{
    const QString server = core::smtpServerForDomain(domain);
    if (!server.isEmpty()) {
            m_store.setValue(kEmailNotifyEmailServer, server);
        notifyWritten();
    }
}

QString ConfigService::normalizedQueryDate(const QDate &today, int maxAheadDays) const
{
    return normalizeQueryDate(m_store.value(kQueryTicketTourDate, QString()).toString(),
                              today, maxAheadDays);
}

void ConfigService::setQueryDate(const QString &date)
{
    m_store.setValue(kQueryTicketTourDate, date);
    notifyWritten();
}

void ConfigService::setStationCodes(const QString &fromCode, const QString &toCode)
{
    // 派生状态没有配置键：直接改活模型（ConfigData::setStationCodes 会标记
    // 版本号，让下一次 ensureFresh() 发布新快照）。没有活模型的纯单测里是空操作。
    if (!AppConfig::instanceExists()) {
        return;
    }
    if (!m_syncModel) {
        // syncModel=false 的 Store 是装载/保存搬运工，不承担界面写入语义。
        return;
    }
    AppConfig::instance().data().setStationCodes(fromCode, toCode);
}

bool ConfigService::studentTicket() const
{
    if (!AppConfig::instanceExists()) {
        return false;
    }
    return AppConfig::instance().data().getGrabTicketSetting().isStudent;
}

void ConfigService::setStudentTicket(bool enabled)
{
    if (!AppConfig::instanceExists() || !m_syncModel) {
        return;
    }
    AppConfig::instance().data().setStudentTicket(enabled);
}

} // namespace core
