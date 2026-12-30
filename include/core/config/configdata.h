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
// 纪律（对应架构评审"配置系统：双数据源 + 隐藏副作用"的结论）：
//  1. 键 ↔ 成员的映射只在 config_bindings.cpp 里写一次；schema 声明键/类型/默认值，
//     装载与保存都遍历同一张表，不再手写两份映射。
//  2. 磁盘写入有两条明确路径（评审 M7：旧注释只写了第一条，排查时会走错方向）：
//     a. 整份提交：AppConfig::commitNow() → ConfigData::saveToStore()，写挂起窗口内
//        的模型键走这条；300ms 去抖，落盘内容等于某个时刻的完整模型。
//     b. 单键即时写：ConfigStore::setValue() 对「界面自管键 / 无 AppConfig 的直构 Store」
//        直接 m_settings.setValue() + sync()，不走去抖提交。模型键在有 AppConfig 时
//        会被 noteExternalWrite 接住并转交给路径 a。
//     两条路径并存，不要假设"磁盘上的值一定来自某次完整提交"。
//  3. 派生校验（抓票间隔下限、出发时间区间）只在 refreshDerived() 里做，且是纯内存
//     操作，不再读磁盘。grabMode 由 grab_mode 键直接装载；只有旧版本没有该键时，
//     loadFromStore() 才用历史布尔推导一次。单键写入因此不产生隐藏 I/O。
//  4. 模型对外部只读：生产代码没有非 const 的字段访问器；真正没有配置键的运行期
//     派生量（站点三字码、学生票查询开关）走显式的 setStationCodes() /
//     setStudentTicket()。scripts/check_config_writes.py 把"生产代码直写公开字段"
//     变成机器可检的违规；它是额外防线，类型契约本身由第 3 条与 getter 的 const
//     返回保证（测试夹具可直接构造字段）。
class ConfigData
{
public:
    // 启动时从 ConfigStore 装载一次。
    void loadFromStore();

    // 把整个模型按绑定表写回 ConfigStore。由 AppConfig::commitNow() 调用
    // （整份提交路径）；磁盘上的内容等于某个时刻的完整模型，而不是零散更新的叠加。
    // 注意单键写入是另一条路径（见文件头纪律 2b），不经这里。
    void saveToStore() const;

    // H2：秘密/凭据键的统一持久化门控。对应"记住"开关关闭时返回 false，
    // 由 ConfigStore::setValue 和 ConfigData::saveToStore 共用，避免单键写入
    // 与退出时整份提交两套口径漂移。
    bool isSecretPersistable(const QString &key) const;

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

    // 查询行的学生票复选框同为纯运行期状态：不落盘、不进 schema，重启后
    // 回到默认成人票；经显式入口改活模型并标记版本，供网络线程快照读取。
    void setStudentTicket(bool enabled);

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
