#include "core/config/config_store.h"

#include <QDebug>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>

#include "core/config/appconfig.h"
#include "core/config/config_bindings.h"
#include "core/config/config_keys.h"
#include "core/config/secret_codec.h"
#include "core/domain/literals.h"

namespace core {

namespace {

// 读跟踪 / 解不开密文表是进程级状态。失效场景：它们是无锁全局：value()/setValue()
// 可以在任意线程被调用（至少测试与非界面工具会这么用），两个线程同时 append
// 或 toggle 就是数据竞争。这里用一把短锁把读写收口——临界区只有一次容器操作，
// 不在锁内做磁盘 I/O。
QMutex gStateMutex;
bool gTrackReads = false;
QStringList gTrackedKeys;
// guard 期间被抑制的写入（见 config_store.h 的 SuppressedWrite）：诊断用，不重放。
// 诊断列表与抑制计数一样是进程级的，必须有所有线程都可见的生命周期；
// thread_local 会让"某线程写入、另一线程取诊断"永远读不到。统一由 gStateMutex 保护。
QList<ConfigStore::SuppressedWrite> gSuppressedWrites;
// 解不开的秘密键（进程级）：磁盘上的原密文要原样保留，见 ConfigStore::isUndecodableSecret。
QSet<QString> gUndecodableSecrets;
// 秘密键最近一次成功保护的 (明文 → 密文) 缓存。saveToStore() 每次整份提交
// 都为所有秘密键重新 protect，在 macOS/Linux 上会为每个键跑一次嵌套事件循环
// 等钥匙串/DPAPI，造成卡顿与退出尾巴。明文没变就复用上次密文，不再调用后端。
// 明文本来就以明文存在于活模型里，缓存不增加暴露面。
// 值里带 codec 指针：切换后端（测试/热插拔）后缓存自动失效，
// 绝不拿旧后端加密的密文当新后端的结果写盘。
QHash<QString, QPair<const SecretCodec *, QPair<QString, QString>>> gSecretProtectCache;

// 解密方向的明文缓存，按 (codec, 密文) 索引。value() 每次读秘密键都会
// decodeSecret()，macOS/Linux 上这是嵌套事件循环 + 最多 20s 后端等待；同一份
// 密文在进程内被反复读取没有理由重复解密。密文里带 codec 指针，切换后端后
// 缓存自动失效。解密成功后同时回填 protect 缓存（明文→密文），使启动后第一次
// 整份提交不再对未变化的秘密键重复 protect。
// macOS/Linux 的 protect() 输出恒定是 prefix + base64(key)，不同明文
// 可能对应同一"密文标记"。解密缓存必须按 (key, 密文, codec) 复合键索引，
// 否则更新凭据后同一进程内再读会命中旧明文并回填过期的 protect 缓存。
QHash<QString, QPair<const SecretCodec *, QString>> gSecretDecodeCache;

static QString decodeCacheKey(const QString &key, const QString &stored)
{
    return key + QLatin1Char('\x1f') + stored;
}

// 带缓存的解密：命中 (codec, key, 密文) 直接返回明文；成功后回填两个方向的缓存。
core::SecretCodec::Result decodeSecretCached(const QString &key, const QString &stored)
{
    const SecretCodec *codec = core::secretCodec();
    if (codec == nullptr) {
        // 没有装实现时保持原语义（core 单测可独立运行）。
        return core::SecretCodec::Result{stored, true, QString()};
    }
    const QString cacheKey = decodeCacheKey(key, stored);
    {
        QMutexLocker locker(&gStateMutex);
        const auto it = gSecretDecodeCache.constFind(cacheKey);
        if (it != gSecretDecodeCache.constEnd() && it->first == codec) {
            return core::SecretCodec::Result{it->second, true, QString()};
        }
    }
    const core::SecretCodec::Result decoded = core::decodeSecret(key, stored);
    if (decoded.ok) {
        QMutexLocker locker(&gStateMutex);
        gSecretDecodeCache.insert(cacheKey, qMakePair(codec, decoded.value));
        // 回填 (明文→密文)：下次 setValue 同一明文直接复用这份密文，不再 protect。
        gSecretProtectCache.insert(key, qMakePair(codec, qMakePair(decoded.value, stored)));
    }
    return decoded;
}

// 删除秘密键时必须同时作废 (明文→密文) 缓存。否则后端条目已被 codec->remove()
// 删掉，而再次 setValue 同一明文会命中旧缓存、把悬空的 keychain/libsecret 标记
// 写回 QSettings，下次启动解不开。调用方不得在持 gStateMutex 时进入 codec->remove()
// 的嵌套事件循环，故这里只做一次短临界区的容器删除。
void clearSecretProtectCache(const QString &key)
{
    QMutexLocker locker(&gStateMutex);
    gSecretProtectCache.remove(key);
    // 解密缓存按密文索引、无法按 key 反查；删除秘密键后清空整个明文缓存
    // （条目数等于秘密键个数，代价很小），避免下次读到旧密文命中过期明文。
    gSecretDecodeCache.clear();
}

} // namespace

QVariant coerceConfigValue(const ConfigField &field, const QVariant &value)
{
    switch (field.type) {
    case ConfigValueType::Bool:
        if (value.typeId() == QMetaType::Bool) {
            return value;
        }
        // 0/1 是 bool 的常见写法（QCheckBox 的历史代码里有 int checked），静默接受。
        if (value.typeId() == QMetaType::Int || value.typeId() == QMetaType::UInt) {
            return value.toInt() != 0;
        }
        if (value.typeId() == QMetaType::QString) {
            // QSettings 在 ini/注册表里把 bool 落成 "true"/"false"，读回来是 QString。
            // 不能走 value.toBool()：Qt 对任意非空字符串（包括 "false"）都返回 true，
            // 会让"关闭"的设置被静默读成"开启"。这里只认明确的布尔字面量。
            const QString text = value.toString().trimmed();
            if (text.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0
                || text == QLatin1String("1")) {
                return true;
            }
            if (text.compare(QStringLiteral("false"), Qt::CaseInsensitive) == 0
                || text == QLatin1String("0") || text.isEmpty()) {
                return false;
            }
            qWarning() << "config" << field.key << "expects bool, got non-boolean string"
                       << text << "-ignored";
            return QVariant();
        }
        if (value.canConvert<bool>()) {
            qWarning() << "config" << field.key << "expects bool, got" << value.typeName()
                       << "-coerced to" << value.toBool();
            return value.toBool();
        }
        break;
    case ConfigValueType::Int:
        if (value.typeId() == QMetaType::Int) {
            return value;
        }
        if (value.typeId() == QMetaType::QString) {
            const QString text = value.toString();
            if (text.isEmpty()) {
                // 空串按 0 处理，不算错。
                return 0;
            }
            bool ok = false;
            const int parsed = text.toInt(&ok);
            if (ok) {
                return parsed;
            }
            // "abc".toInt() 也是 0，失效场景：会把坏配置静默当成 0；这里交给外层
            // 忽略这次读取并回退默认值。
            qWarning() << "config" << field.key << "expects int, got non-numeric string"
                       << text << "-ignored";
            return QVariant();
        }
        if (value.canConvert<int>()) {
            qWarning() << "config" << field.key << "expects int, got" << value.typeName()
                       << "-coerced to" << value.toInt();
            return value.toInt();
        }
        break;
    case ConfigValueType::String:
        if (value.typeId() == QMetaType::QString) {
            return value;
        }
        if (value.canConvert<QString>()) {
            return value.toString();
        }
        break;
    case ConfigValueType::StringList:
        if (value.typeId() == QMetaType::QStringList) {
            return value;
        }
        if (value.typeId() == QMetaType::QString) {
            // 老版本把列表写成逗号分隔的一个字符串（例如收件人）。读取时升级成列表，
            // 下一次保存自然写成 QStringList；否则类型不匹配会被整条丢弃。
            QStringList list;
            const QStringList raw = value.toString().split(QLatin1Char(','));
            for (const QString &item : raw) {
                const QString trimmed = item.trimmed();
                if (!trimmed.isEmpty()) {
                    list.append(trimmed);
                }
            }
            return list;
        }
        // QList<QString> 与 QStringList 在 Qt6 是同一种容器，静默接受。
        if (value.canConvert<QStringList>()) {
            return value.toStringList();
        }
        break;
    case ConfigValueType::ByteArray:
        if (value.typeId() == QMetaType::QByteArray) {
            return value;
        }
        if (value.typeId() == QMetaType::QString) {
            // QSettings 的 ini 后端可能把二进制状态读回成 Latin1 字符串；
            // 原样转回字节，别用 toBase64()——那会改变既有用户配置的含义。
            return value.toString().toLatin1();
        }
        break;
    }
    qWarning() << "config" << field.key << "cannot be converted to" << configTypeName(field.type)
               << "-ignored";
    return QVariant();
}

ConfigStore::ConfigStore(bool syncModel)
    : m_syncModel(syncModel)
{
    // 关闭 QSettings 回退域（fallback）。失效场景：macOS 的 QMacSettingsPrivate
    // 默认会把全局偏好域（kCFPreferencesAnyApplication）、suite 域一起合并进
    // allKeys()/读取（CI 机器全局域自带 46 个键），而 clear()/setValue() 只作用于
    // 应用自己的域：clearAll() 清空成功后 allKeys() 仍非空，被误判成「存储不可写」
    // 而返回失败，界面保持 m_configCleared=false，退出时又把 UI 偏好写回磁盘。
    // Windows 上回退域是 HKLM、IniFormat 是系统级 ini，同样不是本应用该读的数据。
    // 配置的唯一事实来源是本应用自己的存储域，不合并其它域。
    m_settings.setFallbacksEnabled(false);
}

ConfigStore::ConfigWriteGuard::ConfigWriteGuard()
{
    AppConfig::beginWriteSuspend();
}

ConfigStore::ConfigWriteGuard::~ConfigWriteGuard()
{
    AppConfig::endWriteSuspend();
}

QVariant ConfigStore::value(const QString &key, const QVariant &fallback) const
{
    {
        QMutexLocker locker(&gStateMutex);
        if (gTrackReads) {
            gTrackedKeys.append(key);
        }
    }
    const ConfigField *field = findConfigField(key);
    if (!field) {
        qWarning() << "config key" << key << "is not declared in configFields() -read ignored";
        return fallback;
    }
    if (m_syncModel && AppConfig::instanceExists()) {
        // 回填控件应以活模型为准：磁盘是去抖提交的异步快照，无论是否处于
        // ConfigWriteGuard，磁盘上都可能有尚未提交的旧值；从磁盘读出来再写
        // 回模型会把用户刚改的设置覆盖掉。
        // 模型不持有的键（例如界面自管的已选席别）仍回落到磁盘。
        // 活模型里秘密字段一律是明文，这里直接返回，不能再解一次。
        // 非 GUI 线程经 liveDataForRead() 拿到空指针，安全回落到
        // 下面的磁盘/默认值路径，绝不因读到 data() 的 qFatal 而中止进程。
        const ConfigData *live = AppConfig::liveDataForRead();
        if (live != nullptr) {
            const QVariant fromModel = live->value(key);
            if (fromModel.isValid()) {
                return fromModel;
            }
        }
    }
    if (m_settings.contains(key)) {
        QVariant stored = m_settings.value(key);
        const ConfigBinding *binding = findConfigBinding(key);
        if (binding != nullptr && binding->secret) {
            // 秘密字段：磁盘上只有密文，编解码只在持久化层做这一次。
            // value() 对外永远返回模型明文，调用方不需要（也不应该）自己解密。
            const auto decoded = decodeSecretCached(key, stored.toString());
            if (!decoded.ok) {
                // 解不开必须显式报错：不能把密文/乱码静默当成"没设置密码"或
                // "密码错误"交给调用方。
                //
                // 同时把该键记下来：磁盘上的原密文必须原样保留。失效场景：在这里
                // 回落默认值，随后整份提交（saveToStore）会把默认值写回磁盘，
                // 把原密文抹掉——用户换回原机器也再也拿不回原凭据。
                qWarning().noquote() << "config secret" << key
                           << "failed to decode - kept on disk, not overwritten";
                {
                    QMutexLocker locker(&gStateMutex);
                    gUndecodableSecrets.insert(key);
                }
                stored = QVariant(); // 对调用方表现为"没有可用凭据"
            } else {
                stored = QVariant(decoded.value);
            }
        }
        if (stored.isValid()) {
            const QVariant coerced = coerceConfigValue(*field, stored);
            if (coerced.isValid()) {
                return coerced;
            }
        }
    }
    QVariant effectiveDefault = effectiveDefaultValue(*field);
    if (effectiveDefault.isValid()) {
        return effectiveDefault;
    }
    return fallback;
}

void ConfigStore::setValue(const QString &key, const QVariant &value)
{
    const ConfigField *field = findConfigField(key);
    if (!field) {
        qWarning() << "config key" << key << "is not declared in configFields() -write refused";
        return;
    }
    const QVariant coerced = coerceConfigValue(*field, value);
    if (!coerced.isValid()) {
        return;
    }
    // 必须在写盘前拦截。失效场景：先写 QSettings，noteExternalWrite() 再因非 GUI 线程
    // 返回 false，模型没跟上 → 下次 saveToStore() 用模型覆盖磁盘 → 写入静默丢失。
    // 显式拒绝把"看似成功、实则丢失"变成明确失败。syncModel=false 是
    // loadFromStore/saveToStore 的内部全量搬运，由 AppConfig 在正确线程调用，不走这里。
    if (m_syncModel && !AppConfig::isGuiThread()) {
        qWarning().noquote() << "config key" << key
                   << "written from a non-GUI thread - write refused (nothing changed)";
        return;
    }
    if (m_syncModel && AppConfig::isWriteSuspended()) {
        // 两条策略在这里显式分开，不再把 noteExternalWrite 的返回值当耳旁风：
        //   落盘策略 = 抑制（guard 的硬约束，任何键都不写磁盘、不安排提交）
        //   模型策略 = 只有模型持有（有 setter）的键才同步；UI 自管的键无处同步
        const ConfigBinding *binding = findConfigBinding(key);
        if (binding != nullptr && binding->set != nullptr) {
            AppConfig::noteExternalWrite(key, coerced, /*scheduleCommit=*/false);
        } else {
            // 既不落盘、又没有模型可同步 → 这次写入会彻底消失。
            // 静默吞掉正是要修的行为：显式告警并收集，让调用方/测试能看见。
            qWarning().noquote() << "config key" << key
                       << "is not model-owned - write suppressed inside ConfigWriteGuard";
            {
                QMutexLocker locker(&gStateMutex);
                gSuppressedWrites.append(ConfigStore::SuppressedWrite{
                    key, ConfigStore::SuppressedWrite::Op::Set });
            }
        }
        return;
    }
    const ConfigBinding *binding = findConfigBinding(key);
    // 秘密字段在持久化层加密：模型与调用方看到的都是明文，磁盘上只有密文。
    //
    // 两条硬约束：
    //   * 编不出来就不写盘。没有可用的凭据后端时，宁可让用户每次重新输入，
    //     也不能把明文或一把写死在二进制里的"密钥"落到配置文件里。
    //   * 解不开的旧密文不被覆盖。该键这次没有新值时保留磁盘上的原样，
    //     等用户重新输入后再整体替换。
    bool writesToDisk = true;
    QVariant onDisk = coerced;
    // "是否记住"在写入口判定：未勾选时连密文都不产生、不落盘，
    // 模型照常同步（本次登录还要用），删除磁盘键不必等 300ms 后的整份提交。
    if (m_syncModel && !AppConfig::isPersistableKey(key)) {
        writesToDisk = false;
    }

    // PAY/：不可解码标记必须在 noteExternalWrite 之前读取。noteExternalWrite
    // 会经 ConfigData::setValue 清掉该标记（把写入视为"用户重新给了值"），
    // 若放到它之后读，GUI 路径上 undecodable 恒为 false，保护形同虚设，空明文
    // 会被 protectSecret("") 当成成功写盘，原密文永久丢失。
    const bool secretWrite = binding != nullptr && binding->secret && writesToDisk;
    bool undecodable = false;
    if (secretWrite) {
        QMutexLocker locker(&gStateMutex);
        undecodable = gUndecodableSecrets.contains(key);
    }

    // 先把本次明文同步进模型，再保护。protectSecret() 在 macOS/Linux
    // 会跑嵌套事件循环等待钥匙串进程；期间后续按键会重入本函数、用更新的值
    // 再次同步模型。先写模型保证它始终跟随最新输入；记录此刻版本用于返回后
    // 判断模型是否已被重入更新（见下方 modelRewrittenInNestedLoop）。
    quint64 revisionAfterModelWrite = 0;
    if (m_syncModel) {
        AppConfig::noteExternalWrite(key, coerced);
        revisionAfterModelWrite = AppConfig::currentRevision();
    }

    // 只有确实要落盘时才调用 protectSecret。未勾选"记住密码/授权码"
    // 时 writesToDisk=false，绝不能碰系统凭据后端——否则 macOS/Linux 上仍会
    // 把明文写进钥匙串、弹授权框。模型同步已在上方完成，本次登录照常可用。
    if (secretWrite) {
        if (undecodable && coerced.toString().isEmpty()) {
            qWarning().noquote() << "config secret" << key
                       << "keeps its unreadable ciphertext (no new value)";
            writesToDisk = false;
        } else {
            const QString plain = coerced.toString();
            // 明文未变则复用上次密文，不再为每个整份提交都跑一次钥匙串/DPAPI
            // protect（macOS/Linux 上是嵌套事件循环 + 20s 超时）。
            const SecretCodec *codecNow = secretCodec();
            QString cachedCipher;
            bool cacheHit = false;
            {
                QMutexLocker locker(&gStateMutex);
                const auto it = gSecretProtectCache.constFind(key);
                if (it != gSecretProtectCache.constEnd() &&
                    it->first == codecNow && it->second.first == plain) {
                    cachedCipher = it->second.second;
                    cacheHit = true;
                }
            }
            if (cacheHit) {
                onDisk = QVariant(cachedCipher);
            } else {
                const auto encoded = protectSecret(key, plain);
                if (!encoded.ok) {
                    qWarning().noquote() << "config secret" << key
                               << "not persisted:" << encoded.error;
                    writesToDisk = false;
                } else {
                    onDisk = QVariant(encoded.value);
                    {
                        QMutexLocker locker(&gStateMutex);
                        // 明文变更后作废解码缓存与旧 protect 缓存，避免恒定
                        // 密文标记命中旧明文、回填过期凭据。
                        gSecretDecodeCache.clear();
                        gSecretProtectCache.insert(key, qMakePair(codecNow, qMakePair(plain, encoded.value)));
                        // 写成功即表示用户重新给了凭据：这个键不再"解不开"。
                        gUndecodableSecrets.remove(key);
                    }
                }
            }
        }
    }

    // 若 protect 期间模型被嵌套事件循环里的新输入改写，本次的 onDisk
    // 是过期明文对应的密文，不能再写盘覆盖（模型已是最新值，touch() 安排的去抖
    // 提交会把它重新加密落盘）。版本守卫只在有活模型的界面线程路径生效。
    const bool modelRewrittenInNestedLoop =
        m_syncModel && revisionAfterModelWrite != 0
        && AppConfig::currentRevision() != revisionAfterModelWrite;
    // 真正落盘前先比较旧值。非秘密键的磁盘值与 coerced 同类型，归一化后
    // 相等就没有写盘必要（输入框逐字触发时大多如此）；秘密键在磁盘上是密文，
    // 无法与明文直接比较，保持不变。
    bool valueUnchanged = false;
    if (writesToDisk && !modelRewrittenInNestedLoop && !secretWrite
        && m_settings.contains(key)) {
        valueUnchanged = (coerceConfigValue(*field, m_settings.value(key)) == coerced);
    }
    if (writesToDisk && !modelRewrittenInNestedLoop && !valueUnchanged) {
        m_settings.setValue(key, onDisk);
    }

    // 模型已在 protect 之前同步，不再用旧 coerced 回写：若在嵌套循环返回后
    // 回写，会把逐字输入截断成首字符。
    // 契约要求"每次真实写入都落盘"，发生写盘时立即 sync 一次；去抖提交
    // 仍保留用于发布新快照。以下两种情形没有产生新字节，跳过 sync 是纯收益：
    //   * writesToDisk=false（"记住密码"关闭，值只在内存模型中）
    //   * modelRewrittenInNestedLoop / valueUnchanged（本次没有写盘）
    // syncModel=false 是全量搬运，由调用方循环末尾统一 sync。
    if (m_syncModel && writesToDisk && !modelRewrittenInNestedLoop && !valueUnchanged) {
        m_settings.sync();
    }
}

bool ConfigStore::contains(const QString &key) const
{
    return m_settings.contains(key);
}

void ConfigStore::remove(const QString &key)
{
    // 同 setValue：线程检查优先，非 GUI 写入在任何情况下都不该发生。
    if (m_syncModel && !AppConfig::isGuiThread()) {
        qWarning() << "config key" << key
                   << "removed from a non-GUI thread - remove refused (nothing changed)";
        return;
    }
    const ConfigBinding *binding = findConfigBinding(key);
    const ConfigField *field = findConfigField(key);
    // 删除也是"对模型的写入"：把模型里的对应字段退回 schema 默认值，
    // 否则退出时的整份提交会把刚删掉的秘密又写回磁盘。
    // 归一化不能省：动态默认键（候补日期）的 schema 默认是无效 QVariant，直接写回
    // 会让模型变成空串；派生键（grab_ticket_time）的 "" 也解不出时间。
    QVariant resetTo;
    if (field != nullptr) {
        resetTo = binding != nullptr
            ? normalizedDefaultOf(*binding, effectiveDefaultValue(*field))
            : effectiveDefaultValue(*field);
    }

    // guard 下删除不再静默丢弃。模型持有的键先把模型退回默认值（不安排提交），
    // 外层 commitNow() 收口后 m_commitPending 会重跑 saveToStore()——那时模型等于
    // 默认值，saveToStore 会走 store.remove(key) 真正删盘，即"删除意图"的合并回放；
    // 若嵌套循环期间用户又输入了新值，模型已是最新，回放按最后意图保留新值。
    // 无 setter 的 UI 自管键无处同步，保持告警 + 诊断收集（不写盘、不改模型）。
    if (m_syncModel && AppConfig::isWriteSuspended()) {
        if (binding != nullptr && binding->set != nullptr && resetTo.isValid()) {
            if (binding->secret) {
                clearSecretProtectCache(key);
            }
            AppConfig::noteExternalWrite(key, resetTo, /*scheduleCommit=*/false);
        } else {
            qWarning().noquote() << "config key" << key
                       << "remove suppressed inside ConfigWriteGuard";
            {
                QMutexLocker locker(&gStateMutex);
                gSuppressedWrites.append(ConfigStore::SuppressedWrite{
                    key, ConfigStore::SuppressedWrite::Op::Remove });
            }
        }
        return;
    }

    // codec->remove() 在 macOS/Linux 会进嵌套事件循环等钥匙串进程；期间用户
    // 若重新输入同一键（setValue 经 noteExternalWrite 递增 revision），返回后若仍
    // 按陈旧意图删盘 + 退回默认值，就会抹掉刚输入的新值。先记版本，返回后比对。
    const quint64 revisionBeforeRemove = m_syncModel ? AppConfig::currentRevision() : 0;

    // 秘密键删除时同步清掉系统凭据后端里的条目：只删 QSettings 会让
    // 钥匙串/Secret Service 里的明文永久残留。删除失败不阻断配置文件键的移除
    // （配置文件已不再引用它），但经 codec 记日志由 app 层报告。
    if (binding != nullptr && binding->secret) {
        // 磁盘上没有该键时不碰系统凭据后端。saveToStore 的每次整份
        // 提交都会对默认秘密键调用 remove，若这里无条件 codec->remove，
        // macOS/Linux 上就会反复跑外部钥匙串命令阻塞 GUI（最长 20s）。
        if (m_settings.contains(key)) {
            if (const core::SecretCodec *codec = core::secretCodec()) {
                codec->remove(key);
            }
        }
        // 作废 (明文→密文) 缓存，避免随后重存同一明文时把悬空的
        // keychain:v1:/libsecret:v1: 标记写回磁盘。
        clearSecretProtectCache(key);
    }

    const bool modelRewrittenInNestedLoop =
        m_syncModel && revisionBeforeRemove != 0
        && AppConfig::currentRevision() != revisionBeforeRemove;
    if (modelRewrittenInNestedLoop) {
        // 嵌套循环里用户重新输入了该键：新值已同步进模型（并落盘），本次删除
        // 按"最后意图"作废，不能再删盘或把模型退回默认值。
        qWarning().noquote() << "config key" << key
                   << "remove ignored - value was rewritten during secret removal";
        return;
    }

    m_settings.remove(key);
    if (!m_syncModel) {
        return;
    }
    if (field != nullptr) {
        AppConfig::noteExternalWrite(key, resetTo);
    }
}


bool ConfigStore::clearAll()
{
    // 不走逐键 remove()：每次 remove() 都会 noteExternalWrite()→touch() 启动
    // 300ms 去抖提交，秘密键的 codec->remove() 又可能进嵌套事件循环；一旦中途
    // commitNow() 用尚未清完的活模型做整份提交，就会把旧值重新写回磁盘。
    // 在 ConfigWriteGuard 下先清空整个配置作用域（还能带走历史版本遗留的未声明键），
    // 确认磁盘真的清空后再把活模型退回默认值；清除全程同步执行，期间排队的去抖
    // 提交不会触发，返回后由上层立即 commitNow() 用已复位的默认模型收口。
    //
    // 写权限检查是硬要求：进程对配置存储（Windows 上是 HKCU 注册表）没有写权限时
    // （受限令牌/沙箱里运行的典型表现），QSettings 会退化成只读，clear() 不删任何
    // 东西、只把 status 置成 AccessError；此前不检查返回值就弹"已清除"并继续退出，
    // 用户重启后旧配置原封不动，表现为「清除配置不生效」。
    ConfigWriteGuard guard;

    // clear() 会连秘密键的密文一起从配置存储里清掉，凭据后端里的条目要在清空前
    // 记下来，清空成功后逐个删除，避免只在磁盘上删了密文、系统凭据里仍留着条目。
    QStringList secretKeysOnDisk;
    for (const ConfigField &field : configFields()) {
        const QString key = QString::fromLatin1(field.key);
        const ConfigBinding *binding = findConfigBinding(key);
        if (binding != nullptr && binding->secret && m_settings.contains(key)) {
            secretKeysOnDisk.append(key);
        }
    }

    m_settings.clear();
    m_settings.sync();
    if (!m_settings.allKeys().isEmpty()) {
        qWarning().noquote()
            << "config clearAll failed: configuration store is not writable (status"
            << int(m_settings.status()) << "), remaining keys:" << m_settings.allKeys().size();
        // 没清掉就不动活模型：界面里仍是用户的真实配置，不会出现"界面默认、磁盘旧值"的撕裂。
        return false;
    }

    for (const QString &key : secretKeysOnDisk) {
        if (const core::SecretCodec *codec = core::secretCodec()) {
            codec->remove(key);
        }
        clearSecretProtectCache(key);
    }
    for (const ConfigField &field : configFields()) {
        const QString key = QString::fromLatin1(field.key);
        const ConfigBinding *binding = findConfigBinding(key);
        const QVariant resetTo = binding != nullptr
            ? normalizedDefaultOf(*binding, effectiveDefaultValue(field))
            : effectiveDefaultValue(field);
        if (m_syncModel && binding != nullptr && binding->set != nullptr && resetTo.isValid()) {
            AppConfig::noteExternalWrite(key, resetTo, /*scheduleCommit=*/false);
        }
    }
    return true;
}

void ConfigStore::sync()
{
    m_settings.sync();
}

void ConfigStore::setReadTrackingEnabled(bool enabled)
{
    QMutexLocker locker(&gStateMutex);
    gTrackReads = enabled;
    if (!enabled) {
        gTrackedKeys.clear();
    }
}

QStringList ConfigStore::takeTrackedKeys()
{
    QMutexLocker locker(&gStateMutex);
    QStringList keys = gTrackedKeys;
    keys.removeDuplicates();
    gTrackedKeys.clear();
    return keys;
}

QList<ConfigStore::SuppressedWrite> ConfigStore::takeSuppressedWrites()
{
    QMutexLocker locker(&gStateMutex);
    QList<SuppressedWrite> writes = gSuppressedWrites;
    gSuppressedWrites.clear();
    return writes;
}

bool ConfigStore::isUndecodableSecret(const QString &key)
{
    QMutexLocker locker(&gStateMutex);
    return gUndecodableSecrets.contains(key);
}

void ConfigStore::clearUndecodableSecret(const QString &key)
{
    QMutexLocker locker(&gStateMutex);
    gUndecodableSecrets.remove(key);
}

}
