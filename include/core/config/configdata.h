#ifndef APP_DATA_CONFIGDATA_H
#define APP_DATA_CONFIGDATA_H

#include "core/domain/user_config.h"
#include "core/domain/grab_setting.h"
#include "core/domain/notify_setting.h"
#include "core/domain/pay_setting.h"
#include "core/domain/general_setting.h"

#include <QString>
#include <QVariant>

// 配置的唯一内存模型。
//
// 三条纪律（对应架构评审"配置系统：双数据源 + 隐藏副作用"的结论）：
//  1. 键 ↔ 成员的映射只在 config_bindings.cpp 里写一次；schema 声明键/类型/默认值，
//     装载与保存都遍历同一张表，不再手写两份映射。
//  2. 写磁盘只发生在 ConfigData::saveToStore() 里，而且只有 AppConfig::commitNow()
//     调用它；界面侧通过 ConfigStore::setValue() 写一项时，ConfigStore 负责
//     "写盘 + 同步本模型 + 去抖提交快照"，不需要再手工双写。
//  3. 派生校验（抓票间隔下限、出发时间区间）只在 refreshDerived() 里做，且是纯内存
//     操作，不再读磁盘。grabMode 由 grab_mode 键直接装载；只有旧版本没有该键时，
//     loadFromStore() 才用历史布尔推导一次。单键写入因此不产生隐藏 I/O。
//  4. 模型对外部只读：不提供非 const 的字段访问器；真正没有配置键的运行期派生量
//     （站点三字码）走显式的 setStationCodes()。scripts/check_config_writes.py
//     把"生产代码直写公开字段"变成机器可检的违规，而不是靠评审时自觉。
class ConfigData
{
public:
    // 启动时从 ConfigStore 装载一次。
    void loadFromStore();

    // 把整个模型按绑定表写回 ConfigStore。只由 AppConfig::commitNow() 调用，
    // 因此磁盘上的内容永远等于某个时刻的完整模型，而不是零散更新的叠加。
    void saveToStore() const;

    // 由 ConfigStore::setValue() 转调：把单个键写进模型（不落盘）。
    // 返回 false 表示该键不归模型所有（界面自有状态或历史键）。
    bool setValue(const QString &key, const QVariant &value);

    // 读取模型里的一个键（界面初始化用），键不归模型所有时返回无效 QVariant。
    QVariant value(const QString &key) const;

    // 对外部一律只读：网络线程拿到的是 const 快照，界面侧也不再能靠
    // 非 const 引用绕过 ConfigStore 直接改模型。持久化键的唯一写入口是
    // ConfigStore::setValue() → ConfigData::setValue()（经绑定表）。
    const struct UserConfig &getUserConfig() const;
    const struct UserLoginInfo &getUserLoginInfo() const;
    const struct GrabTicketSetting &getGrabTicketSetting() const;

    // 站点目录解析出的三字码是运行期派生状态：没有配置键、不落盘、也不进
    // 默认值比较。给它一个显式入口，避免界面直接写 UserConfig 的公开字段。
    void setStationCodes(const QString &fromCode, const QString &toCode);

    struct UserConfig userConfig;
    struct UserLoginInfo loginInfo;
    struct GrabTicketSetting grabSetting;
    struct GeneralSetting generalSetting;
    struct CandidateSetting candidateSetting;
    struct NotifySetting notifySetting;
    struct PaySetting paySetting;

private:
    // 把间隔与时间区间夹回合法区间。纯内存操作，不读 QSettings。
    void refreshDerived();
};

#endif // APP_DATA_CONFIGDATA_H
