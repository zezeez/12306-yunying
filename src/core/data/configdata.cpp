#include "core/data/configdata.h"

#include "core/data/candidate_end_minutes.h"
#include "core/data/config_bindings.h"
#include "core/data/config_keys.h"
#include "core/data/config_schema.h"
#include "core/data/config_store.h"

#include <QDebug>

struct UserConfig &ConfigData::getUserConfig()
{
    return userConfig;
}

const struct UserConfig &ConfigData::getUserConfig() const
{
    return userConfig;
}

struct UserLoginInfo &ConfigData::getUserLoginInfo()
{
    return loginInfo;
}

const struct UserLoginInfo &ConfigData::getUserLoginInfo() const
{
    return loginInfo;
}

void ConfigData::setUserLoginName(QString name)
{
    loginInfo.userName = name;
}

void ConfigData::setUserLoginPaswd(QString passwd)
{
    loginInfo.passwd = passwd;
}

struct GrabTicketSetting &ConfigData::getGrabTicketSetting()
{
    return grabSetting;
}

const struct GrabTicketSetting &ConfigData::getGrabTicketSetting() const
{
    return grabSetting;
}

void ConfigData::loadFromStore()
{
    // 装载只遍历绑定表：schema 声明键/类型/默认值，绑定表声明键 → 成员。
    // 两边只要有一边漏项，tests/tst_config.cpp 的覆盖断言就会失败，
    // 不再出现"schema 里有键、loader 忘了读、重启后静默丢状态"的漂移。
    // syncModel 关掉：这一遍是在用磁盘值覆盖模型，不能让 ConfigStore 反过来同步模型。
    core::ConfigStore store(/*syncModel=*/false);

    const QString grabModeKey = QLatin1String(core::kGrabSettingGrabMode);
    const bool hasGrabMode = store.contains(grabModeKey);
    bool legacyCustom = false;
    bool legacyRandom = false;

    for (const core::ConfigBinding &binding : core::configBindings()) {
        const QString key = QLatin1String(binding.key);
        const QVariant stored = store.value(key);

        // 旧版本只把模式写成三个布尔，没有 grab_mode。先把要用的两个留下来，
        // 等整张表读完再统一推导，避免被绑定表的遍历顺序影响。
        if (key == QLatin1String(core::kGrabSettingGrabCustom)) {
            legacyCustom = stored.toBool();
        } else if (key == QLatin1String(core::kGrabSettingGrabRandom)) {
            legacyRandom = stored.toBool();
        }

        if (binding.set == nullptr) {
            continue;
        }
        // store.value() 已在持久化层把秘密字段解码成明文，这里直接装载即可。
        binding.set(*this, stored);
    }

    // 只有新键不存在时才走旧数据迁移。注意 grab_fixed_time 现在只表示
    // "定时抢票（按时刻触发）"的复选框，不再参与模式推导——这两个功能曾经
    // 共用一个键，正是模式被反复改写的根源。
    if (!hasGrabMode) {
        if (legacyCustom) {
            grabSetting.grabMode = ECUSTOM;
        } else if (legacyRandom) {
            grabSetting.grabMode = ERANDOM;
        } else {
            // 短间隔与已下线的长间隔/长短交叉都回落到默认模式。
            grabSetting.grabMode = ESHORTINTERVAL;
        }
    }

    refreshDerived();
}

void ConfigData::saveToStore() const
{
    core::ConfigStore store(/*syncModel=*/false);
    for (const core::ConfigBinding &binding : core::configBindings()) {
        if (binding.get == nullptr) {
            continue;
        }
        const QString key = QLatin1String(binding.key);
        const QVariant modelValue = binding.get(*this);
        const core::ConfigField *field = core::findConfigField(key);
        // 等于 schema 默认值的项不落盘：磁盘上只留"用户改过"的东西，
        // 这样"取消记住密码"删掉的键不会被退出时的整份提交又写回来。
        if (field != nullptr && field->defaultValue.isValid() && modelValue == field->defaultValue) {
            store.remove(key);
            continue;
        }
        // 秘密字段由持久化层负责加密（ConfigStore::setValue），模型里只有明文。
        store.setValue(key, modelValue);
    }
}

bool ConfigData::setValue(const QString &key, const QVariant &value)
{
    const core::ConfigBinding *binding = core::findConfigBinding(key);
    if (binding == nullptr || binding->set == nullptr) {
        return false;
    }
    binding->set(*this, value);
    refreshDerived();
    return true;
}

QVariant ConfigData::value(const QString &key) const
{
    const core::ConfigBinding *binding = core::findConfigBinding(key);
    if (binding == nullptr || binding->get == nullptr) {
        return QVariant();
    }
    return binding->get(*this);
}

void ConfigData::refreshDerived()
{
    // 这里只做"把模型夹回合法区间"，不再读磁盘。grabMode 由 grab_mode 键
    // 直接装载；旧版本没有该键时，loadFromStore() 会用已经读到的历史布尔推导一次。
    // 单键写入不再反向读取 QSettings，模型更新因此是纯内存操作，不会产生隐藏 I/O。

    // 已下线的长间隔/长短交叉不再有界面入口：读到旧值或手改值都回落到默认模式。
    if (grabSetting.grabMode != ESHORTINTERVAL && grabSetting.grabMode != ERANDOM &&
        grabSetting.grabMode != EFIXEDTIME && grabSetting.grabMode != ECUSTOM) {
        grabSetting.grabMode = ESHORTINTERVAL;
    }

    if (grabSetting.grabIntervalSeconds < 1) {
        grabSetting.grabIntervalSeconds = 1;
    }

    // 出发时间过滤：0..23 与 (start+1)..24，越界值直接夹回合法区间。
    generalSetting.startTimeRange1 = qBound(0, generalSetting.startTimeRange1, 23);
    generalSetting.startTimeRange2 =
        qBound(generalSetting.startTimeRange1 + 1, generalSetting.startTimeRange2, 24);
}
