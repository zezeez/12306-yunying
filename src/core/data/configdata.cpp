#include "core/data/configdata.h"

#include "core/data/candidate_end_minutes.h"
#include "core/data/config_bindings.h"
#include "core/data/config_keys.h"
#include "core/data/config_schema.h"
#include "core/data/config_store.h"
#include "core/data/secret_codec.h"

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
    for (const core::ConfigBinding &binding : core::configBindings()) {
        const QVariant stored = store.value(QLatin1String(binding.key));
        if (binding.set == nullptr) {
            continue;
        }
        // 秘密字段磁盘上是密文，模型里一律明文。
        binding.set(*this, binding.secret ? QVariant(core::unprotectSecret(stored.toString())) : stored);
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
    // grabMode 是唯一的模式真相；三个历史布尔（custom/random/short）只用来还原它。
    core::ConfigStore store(/*syncModel=*/false);
    const bool custom = store.value(core::kGrabSettingGrabCustom).toBool();
    const bool random = store.value(core::kGrabSettingGrabRandom).toBool();
    if (custom) {
        grabSetting.grabMode = ECUSTOM;
    } else if (grabSetting.fixedTimeGrab) {
        grabSetting.grabMode = EFIXEDTIME;
    } else if (random) {
        grabSetting.grabMode = ERANDOM;
    } else {
        // 短间隔与"四种模式全关"都落到默认模式：长间隔/长短交叉界面已下掉。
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
