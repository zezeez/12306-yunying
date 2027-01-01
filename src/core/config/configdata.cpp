#include "core/config/configdata.h"

#include "core/config/appconfig.h"
#include "core/config/candidate_end_minutes.h"
#include "core/config/config_bindings.h"
#include "core/config/config_keys.h"
#include "core/config/config_schema.h"
#include "core/config/config_store.h"

#include <QDebug>

const struct UserConfig &ConfigData::getUserConfig() const
{
    return userConfig;
}

const struct UserLoginInfo &ConfigData::getUserLoginInfo() const
{
    return loginInfo;
}

const struct GrabTicketSetting &ConfigData::getGrabTicketSetting() const
{
    return grabSetting;
}

void ConfigData::setStationCodes(const QString &fromCode, const QString &toCode)
{
    // 三字码由站名 + 站点目录推导，没有配置键；这里只更新内存模型，
    // 不触发 ConfigStore，避免把派生状态伪装成持久化键。
    // 但活模型确实变了：必须标记版本，否则 AppConfig 的 COW 快照会一直停在旧三字码。
    userConfig.staFromCode = fromCode;
    userConfig.staToCode = toCode;
    AppConfig::noteModelMutation();
}

void ConfigData::setStudentTicket(bool enabled)
{
    // 学生票复选框不入持久化配置：只更新内存模型并标记版本，
    // 不触发 ConfigStore，避免把运行期选择伪装成持久化键。
    grabSetting.isStudent = enabled;
    AppConfig::noteModelMutation();
}

void ConfigData::loadFromStore()
{
    // 装载只遍历绑定表：schema 声明键/类型/默认值，绑定表声明键 → 成员。
    // 两边只要有一边漏项，tests/core/config/tst_config.cpp 的覆盖断言就会失败，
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

bool ConfigData::isSecretPersistable(const QString &key) const
{
    // 把"记住"开关与秘密键的映射收敛到单一入口；三个开关分别门控
    // 自己的秘密，未勾选时单键写入与退出整份提交都不落盘。
    if (key == QLatin1String(core::kLoginPasswd)
        || key == QLatin1String(core::kLoginUsername)) {
        return loginInfo.keepPasswd;
    }
    if (key == QLatin1String(core::kEmailNotifyAuthCode)) {
        return notifySetting.emailNotify.keepAuthCode;
    }
    if (key == QLatin1String(core::kWxNotifySendKey)) {
        return notifySetting.wxNotify.keepSendKey;
    }
    if (key == QLatin1String(core::kWebhookNotifyUrl)) {
        return notifySetting.webhookNotify.keepUrl;
    }
    return true;
}

void ConfigData::saveToStore() const
{
    core::ConfigStore store(/*syncModel=*/false);
    for (const core::ConfigBinding &binding : core::configBindings()) {
        if (binding.get == nullptr) {
            continue;
        }
        const QString key = QLatin1String(binding.key);
        // 未勾选对应"记住"开关时，秘密只留在本次运行的内存快照里，绝不回写磁盘；
        // 同时清掉旧落盘值，避免关掉开关后重启仍读到上一份授权码/SendKey。
        if (!isSecretPersistable(key)) {
            // 磁盘上没有就不删——ConfigStore::remove 对秘密键会调
            // codec->remove（macOS/Linux 上跑外部钥匙串命令，GUI 最长阻塞 20s）。
            if (store.contains(key)) {
                store.remove(key);
            }
            continue;
        }
        // 解不开的秘密键原样保留：整份提交既不能把它当成"没设置过"删掉，
        // 也不能用默认值盖掉。用户换回原机器时，那份原密文还得能用。
        if (core::ConfigStore::isUndecodableSecret(key)) {
            continue;
        }
        const QVariant modelValue = binding.get(*this);
        const core::ConfigField *field = core::findConfigField(key);
        // 等于有效默认值的项不落盘：磁盘上只留"用户改过"的东西，
        // 这样"取消记住密码"删掉的键不会被退出时的整份提交又写回来。
        // 两处归一化都不可省：effectiveDefaultValue 处理动态默认（候补日期默认当天），
        // normalizedDefaultOf 把静态默认搬进 getter 的表示空间（grab_ticket_time 的
        // "" 会变成 "00:00:00"），否则这两类键永远被判成"改过"而反复落盘。
        QVariant defaultValue;
        if (field != nullptr) {
            defaultValue = core::normalizedDefaultOf(binding, core::effectiveDefaultValue(*field));
        }
        if (defaultValue.isValid() && modelValue == defaultValue) {
            // 默认秘密键（kLoginPasswd / kEmailNotifyAuthCode）在每次
            // 整份提交都会被判成"等于默认值"而 remove；磁盘上本就没有该键时
            // 跳过，避免反复触发 codec->remove 的外部钥匙串命令阻塞 GUI。
            if (store.contains(key)) {
                store.remove(key);
            }
            continue;
        }
        // 秘密字段由持久化层负责加密（ConfigStore::setValue），模型里只有明文。
        store.setValue(key, modelValue);
    }
    // 全量搬运的 Store 不逐键 sync（见 config_store.cpp）。这里统一刷一次：
    // 一次 commitNow() 只有这一次显式落盘，而不是每个键一次 + 每个 Store 析构再一次。
    store.sync();
}

bool ConfigData::setValue(const QString &key, const QVariant &value)
{
    const core::ConfigBinding *binding = core::findConfigBinding(key);
    if (binding == nullptr || binding->set == nullptr) {
        return false;
    }
    binding->set(*this, value);
    // 只有用户真正给了新秘密（非空）才清 undecodable 标记。
    // 空值 setValue（界面编辑框清空/反序列化 coerced 为空串）清标会让 300ms 后
    // 的整份提交把"解不开的旧密文"当成默认空值删盘——换机器/换用户后那份
    // 原密文本可人工恢复，却永久丢失。空值保持标记，saveToStore 会原样保留。
    if (binding->secret && !value.toString().isEmpty()) {
        core::ConfigStore::clearUndecodableSecret(key);
    }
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
        grabSetting.grabMode != EFASTINTERVAL && grabSetting.grabMode != ECUSTOM) {
        grabSetting.grabMode = ESHORTINTERVAL;
    }

    if (grabSetting.grabIntervalSeconds < 1) {
        grabSetting.grabIntervalSeconds = 1;
    }

    // 定时抢票优化：手改配置或旧版本残留的越界值一律夹回默认（不提前）。
    if (grabSetting.fixedTimeOptimize != EGRABTIMEOPTIMIZENONE &&
        grabSetting.fixedTimeOptimize != EGRABTIMEOPTIMIZEHALFRTT &&
        grabSetting.fixedTimeOptimize != EGRABTIMEOPTIMIZEQUARTERRTT) {
        grabSetting.fixedTimeOptimize = EGRABTIMEOPTIMIZENONE;
    }

    // 静音车厢席位偏好：手改配置或旧版本残留的越界值一律夹回合法区间，
    // 否则下单时会拼出官网不认识的 is_jy 取值。
    if (grabSetting.silentCarMode != ESILENTCARNONE &&
        grabSetting.silentCarMode != ESILENTCARPREFER &&
        grabSetting.silentCarMode != ESILENTCARAVOID) {
        grabSetting.silentCarMode = ESILENTCARNONE;
    }

    // 出发时间过滤：0..23 与 (start+1)..24，越界值直接夹回合法区间。
    generalSetting.startTimeRange1 = qBound(0, generalSetting.startTimeRange1, 23);
    generalSetting.startTimeRange2 =
        qBound(generalSetting.startTimeRange1 + 1, generalSetting.startTimeRange2, 24);
}
