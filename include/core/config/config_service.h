#ifndef CORE_CONFIG_CONFIG_SERVICE_H
#define CORE_CONFIG_CONFIG_SERVICE_H

#include "core/config/config_store.h"
#include "core/domain/login_credentials.h"
#include "core/domain/time_window.h"

#include <QDate>
#include <functional>
#include <QString>
#include <QVariant>

namespace core {

// 配置的唯一读写门面。视图不再构造 ConfigStore，而是拿一个由组合根注入的
// ConfigService：它内部持有唯一的 ConfigStore，并把归一化、互斥校验、时间
// 区间闭包等领域规则收在 core，视图只做「控件 ↔ DTO」绑定。
//
// 通用 value/setValue/remove 与 ConfigStore 同签名，方便把旧调用点机械迁移；
// typed 接口（凭据 / 时间区间 / smtp / 查询日期）才是新代码应当使用的入口。
class ConfigService
{
public:
    explicit ConfigService(bool syncModel = true);

    using ConfigWriteGuard = ConfigStore::ConfigWriteGuard;

    QVariant value(const QString &key, const QVariant &fallback = QVariant()) const;
    void setValue(const QString &key, const QVariant &value);
    void remove(const QString &key);
    // 清除全部持久化配置并把活模型退回默认值（仅界面线程）。
    // 返回 false 表示配置存储不可写（受限/沙箱进程里注册表只读），此时磁盘与模型
    // 保持原样，调用方必须向用户报错而不是提示已清除。
    bool clearAll();
    bool contains(const QString &key) const;

    // 用户名裁剪、密码原样保留，规则来自 LoginCredentials DTO。
    LoginCredentials credentials() const;
    void setCredentials(const LoginCredentials &credentials);

    // 四个键一起写；端点是规范化的 0..23 小时，跨日由 crossesMidnight 表达。
    TimeWindow trainTimeWindow() const;
    void setTrainTimeWindow(const TimeWindow &window);

    // 域名 → SMTP 主机映射的纯规则与写回口。
    QString smtpServerForDomain(const QString &domain) const;
    void setSmtpServerForDomain(const QString &domain);

    // 查询日期的规范化与写回。
    QString normalizedQueryDate(const QDate &today, int maxAheadDays = 14) const;
    void setQueryDate(const QString &date);

    // 站点三字码是"站名 + 站点目录"的派生状态，没有配置键、不落盘；
    // 视图不再持有可变 ConfigData，统一经这里改活模型并标记版本。
    void setStationCodes(const QString &fromCode, const QString &toCode);

    // 学生票复选框是纯运行期状态，没有配置键也不落盘；统一经活模型读写。
    bool studentTicket() const;
    void setStudentTicket(bool enabled);

    // 非 QObject core 类通过窄回调把「配置已写入」事实交给界面层；
    // 不持有 QObject，避免线程亲和性进入 core。
    using WriteObserver = std::function<void()>;
    void setWriteObserver(WriteObserver observer);

private:
    void notifyWritten();
    ConfigStore m_store;
    bool m_syncModel = true;
    WriteObserver m_writeObserver;
};

} // namespace core

#endif // CORE_CONFIG_CONFIG_SERVICE_H
