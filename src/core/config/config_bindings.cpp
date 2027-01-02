#include "core/config/config_bindings.h"

#include "core/config/candidate_end_minutes.h"
#include "core/config/config_keys.h"

#include <QRegularExpression>
#include <QStringList>
#include <QTime>

namespace core {

namespace {

// 简单标量的绑定写成宏，避免 74 条几乎相同的 lambda 淹没真正的特殊逻辑。
#define CFG_BOOL(key, member)                                                                      \
    {                                                                                              \
        key, [](const ConfigData &d) -> QVariant { return QVariant(d.member); },                   \
            [](ConfigData &d, const QVariant &v) { d.member = v.toBool(); }, false                 \
    }

#define CFG_INT(key, member)                                                                       \
    {                                                                                              \
        key, [](const ConfigData &d) -> QVariant { return QVariant(d.member); },                   \
            [](ConfigData &d, const QVariant &v) { d.member = v.toInt(); }, false                  \
    }

#define CFG_STR(key, member)                                                                       \
    {                                                                                              \
        key, [](const ConfigData &d) -> QVariant { return QVariant(d.member); },                   \
            [](ConfigData &d, const QVariant &v) { d.member = v.toString(); }, false               \
    }

#define CFG_SECRET_STR(key, member)                                                                \
    {                                                                                              \
        key, [](const ConfigData &d) -> QVariant { return QVariant(d.member); },                   \
            [](ConfigData &d, const QVariant &v) { d.member = v.toString(); }, true                \
    }

// 抓票间隔的三个历史布尔（grab/custom、grab/random、grab/short）已不再对应独立字段：
// 模型里只有 grabMode 一份真相（由 grab_mode 键直接装载）。保存时仍由 grabMode 反推这三个
// 布尔写盘，供旧版本读取；装载时 set 为空指针，不写模型——旧配置的迁移由
// ConfigData::loadFromStore() 在缺少 grab_mode 键时统一做一次。
#define CFG_MODE_FLAG(key, modeValue)                                                                                  \
    {key, [](const ConfigData& d) -> QVariant { return QVariant(d.grabSetting.grabMode == (modeValue)); }, nullptr,    \
     false}

QString grabTicketTimeText(const ConfigData &data)
{
    return QStringLiteral("%1:%2:%3")
        .arg(data.grabSetting.grabTicketHour, 2, 10, QLatin1Char('0'))
        .arg(data.grabSetting.grabTicketMinute, 2, 10, QLatin1Char('0'))
        .arg(data.grabSetting.grabTicketSecond, 2, 10, QLatin1Char('0'));
}

int musicIndexFromPath(const QString &path)
{
    static const QRegularExpression pattern(QStringLiteral("preset(\\d+)\\.mp3"));
    const QRegularExpressionMatch match = pattern.match(path);
    if (!match.hasMatch()) {
        return 0;
    }
    bool ok = false;
    const int index = match.captured(1).toInt(&ok);
    return ok ? index : 0;
}

int candidateIndexFromMinutes(int minutes)
{
    const QVector<int> &minutesList = candidateEndMinutes();
    const int index = static_cast<int>(minutesList.indexOf(minutes));
    return index >= 0 ? index : 0;
}

}

const QList<ConfigBinding> &configBindings()
{
    static const QList<ConfigBinding> bindings = {
        // 候补
        CFG_BOOL(kCandidateSettingAcceptNewTrain, candidateSetting.acceptNewTrain),
        CFG_BOOL(kCandidateSettingAcceptNoSeat, candidateSetting.acceptNoSeat),
        CFG_BOOL(kCandidateSettingCandidateTicket, candidateSetting.isCandidate),
        { kCandidateSettingEndCandidateIndex,
          [](const ConfigData &d) -> QVariant {
              return QVariant(candidateIndexFromMinutes(d.candidateSetting.selectedEndCandidateMinutes));
          },
          [](ConfigData &d, const QVariant &v) {
              const QVector<int> &minutesList = candidateEndMinutes();
              const int index = v.toInt();
              if (index >= 0 && index < minutesList.size()) {
                  d.candidateSetting.selectedEndCandidateMinutes = minutesList.at(index);
              }
          },
          false },
        CFG_STR(kCandidateSettingExtraDate, candidateSetting.extraCandidateDate),
        CFG_STR(kCandidateSettingExtraDate2, candidateSetting.extraCandidateDate2),
        CFG_BOOL(kCandidateSettingExtraDate2En, candidateSetting.extraCandidateDate2En),
        CFG_BOOL(kCandidateSettingExtraDateEn, candidateSetting.extraCandidateDateEn),
        CFG_INT(kCandidateSettingExtraEndHour, candidateSetting.extraCandidateEndHour),
        CFG_INT(kCandidateSettingExtraStartHour, candidateSetting.extraCandidateStartHour),
        CFG_BOOL(kCandidateSettingForceCandidate, candidateSetting.forceCandidate),
        CFG_BOOL(kCandidateSettingOnlyCandidate, candidateSetting.onlyCandidate),
        CFG_BOOL(kCandidateSettingPrioCandidate, candidateSetting.prioCandidate),
        // CDN 代理只在设置页与网络层之间流转，不进 ConfigData 快照。
        { kCdnProxyEnabled, nullptr, nullptr, false },
        { kCdnProxyIpList, nullptr, nullptr, false },
        // 下拉框选中项与 ip_list 一样是 UI 自管键，不进 ConfigData 快照。
        { kCdnProxySelectedIp, nullptr, nullptr, false },
        { kCdnProxyPort, nullptr, nullptr, false },
        // 地域选择与解析模式同样只由设置页自管，不进 ConfigData 快照。
        { kCdnDnsRegion, nullptr, nullptr, false },
        { kCdnDnsMode, nullptr, nullptr, false },

        // 通知：邮箱
        CFG_BOOL(kEmailNotifyAdvanceMode, notifySetting.emailNotify.advanceMode),
        CFG_SECRET_STR(kEmailNotifyAuthCode, notifySetting.emailNotify.authCode),
        CFG_BOOL(kEmailNotifyEmailEnableSsl, notifySetting.emailNotify.enableSsl),
        CFG_BOOL(kEmailNotifyEmailNotifyEn, notifySetting.emailNotify.notifyEmailEnable),
        { kEmailNotifyEmailPort,
          [](const ConfigData &d) -> QVariant { return QVariant(int(d.notifySetting.emailNotify.emailPort)); },
          [](ConfigData &d, const QVariant &v) {
              d.notifySetting.emailNotify.emailPort = static_cast<quint16>(v.toInt());
          },
          false },
        CFG_STR(kEmailNotifyEmailServer, notifySetting.emailNotify.emailServer),
        CFG_BOOL(kEmailNotifyKeepAuthCode, notifySetting.emailNotify.keepAuthCode),
        { kEmailNotifyReceiverMailAddress,
          [](const ConfigData &d) -> QVariant {
              QStringList list;
              for (const QString &item : d.notifySetting.emailNotify.receiverEmailAddress) {
                  list.append(item);
              }
              return QVariant(list);
          },
          [](ConfigData &d, const QVariant &v) {
              d.notifySetting.emailNotify.receiverEmailAddress = v.toStringList();
          },
          false },
        CFG_STR(kEmailNotifySenderMailDdress, notifySetting.emailNotify.senderEmailAddress),

        // 抢票
        CFG_BOOL(kGrabSettingAcceptNewTrain, grabSetting.acceptNewTrain),
        CFG_BOOL(kGrabSettingAutoFrozenTrain, grabSetting.autoFrozenTrain),
        CFG_BOOL(kGrabSettingFastSubmit, grabSetting.fastSubmit),
        // 定时抢票优化直接存 enum GRABTIMEOPTIMIZEE；越界值在 refreshDerived() 里夹回。
        { kGrabSettingFixedTimeOptimize,
          [](const ConfigData &d) -> QVariant { return QVariant(int(d.grabSetting.fixedTimeOptimize)); },
          [](ConfigData &d, const QVariant &v) {
              d.grabSetting.fixedTimeOptimize = static_cast<GRABTIMEOPTIMIZEE>(v.toInt());
          },
          false },
        CFG_INT(kGrabSettingFrozenSeconds, grabSetting.frozenSeconds),
        CFG_MODE_FLAG(kGrabSettingGrabCustom, ECUSTOM),
        CFG_BOOL(kGrabSettingGrabFixedTime, grabSetting.fixedTimeGrab),
        { kGrabSettingGrabMode,
          [](const ConfigData &d) -> QVariant { return QVariant(int(d.grabSetting.grabMode)); },
          [](ConfigData &d, const QVariant &v) {
              d.grabSetting.grabMode = static_cast<GRABTICKETMODEE>(v.toInt());
          },
          false },
        CFG_MODE_FLAG(kGrabSettingGrabRandom, ERANDOM),
        CFG_INT(kGrabSettingGrabSeconds, grabSetting.grabIntervalSeconds),
        CFG_MODE_FLAG(kGrabSettingGrabShort, ESHORTINTERVAL),
        // 历史 "0" 哨兵与 "MM-dd" 由 GrabSettingsPage 载入时规范化并写回；
        // 绑定层保持纯往返，避免动态"明天"破坏 schema 默认值的往返契约。
        CFG_STR(kGrabSettingGrabTicketDate, grabSetting.grabTicketDate),
        { kGrabSettingGrabTicketTime,
          [](const ConfigData &d) -> QVariant { return QVariant(grabTicketTimeText(d)); },
          [](ConfigData &d, const QVariant &v) {
              const QString text = v.toString();
              // 旧版本用 "hh:mm:ss"（12 小时制）写盘，这里两种格式都接受。
              QTime grabTime = QTime::fromString(text, QStringLiteral("HH:mm:ss"));
              if (!grabTime.isValid()) {
                  grabTime = QTime::fromString(text, QStringLiteral("hh:mm:ss"));
              }
              if (grabTime.isValid()) {
                  d.grabSetting.grabTicketHour = grabTime.hour();
                  d.grabSetting.grabTicketMinute = grabTime.minute();
                  d.grabSetting.grabTicketSecond = grabTime.second();
              }
          },
          false },
        CFG_INT(kGrabSettingNewTrainEndHour, grabSetting.newTrainEndHour),
        CFG_INT(kGrabSettingNewTrainStartHour, grabSetting.newTrainStartHour),
        CFG_BOOL(kGrabSettingQueryMidStation, grabSetting.queryMidStation),
        // 静音车厢席位偏好直接存 enum SILENTCARMODEE；越界值在 refreshDerived() 里夹回。
        { kGrabSettingSilentCarMode,
          [](const ConfigData &d) -> QVariant { return QVariant(int(d.grabSetting.silentCarMode)); },
          [](ConfigData &d, const QVariant &v) {
              d.grabSetting.silentCarMode = static_cast<SILENTCARMODEE>(v.toInt());
          },
          false },

        // 登录：密码在磁盘上是密文，模型里是明文。
        CFG_BOOL(kLoginKeepPasswd, loginInfo.keepPasswd),
        CFG_SECRET_STR(kLoginPasswd, loginInfo.passwd),
        CFG_STR(kLoginUsername, loginInfo.userName),

        // 支付
        CFG_BOOL(kPaySettingActivePay, paySetting.activePay),
        { kPaySettingPayMethod,
          [](const ConfigData &d) -> QVariant { return QVariant(int(d.paySetting.payMethod)); },
          [](ConfigData &d, const QVariant &v) {
              // 配置文件可能被手工编辑/损坏，负值或越界值会让
              // banks[payMethod] 负下标越界（release UB）。统一 clamp 到枚举范围内。
              const int raw = v.toInt();
              const int clamped = (raw >= 0 && raw < EPAYMETHODMAX) ? raw : EALIPAY;
              d.paySetting.payMethod = static_cast<enum PayMethodE>(clamped);
          },
          false },

        // 查询条件
        CFG_BOOL(kQueryTicketAnonymousQuery, userConfig.anonymousQuery),
        CFG_STR(kQueryTicketFromStationName, userConfig.staFromName),
        CFG_STR(kQueryTicketToStationName, userConfig.staToName),
        CFG_STR(kQueryTicketTourDate, userConfig.tourDate),

        // 外观主题：main.cpp 启动时读、通用设置页写，双方都经 ConfigService，
        // 不进 ConfigData（与已选席别同类的界面自管键）。schema 里登记
        // 是为了让 ConfigService 接受写入。
        { kAppearanceTheme, nullptr, nullptr, false },
        // 顶栏渐变预设：外观设置页写、主窗口读后落到 QSS 属性选择器，
        // 不进 ConfigData（与外观主题同类的界面自管键）。
        { kAppearanceTopGradient, nullptr, nullptr, false },

        // 席别优先级
        CFG_BOOL(kSeatTypePriceHighSeatType, grabSetting.seatTypePrio.priceHighSeatTypePrio),
        CFG_BOOL(kSeatTypePriceLowSeatType, grabSetting.seatTypePrio.priceLowSeatTypePrio),
        CFG_BOOL(kSeatTypePriceLowSufficient, grabSetting.seatTypePrio.priceLowSeatTypePrioWhensufficient),
        // 已选席别由席别对话框直接维护（SelectionModel），不进 ConfigData。
        { kSeatTypeSelectedSeatType, nullptr, nullptr, false },
        CFG_BOOL(kSeatTypeStrictSeatType, grabSetting.seatTypePrio.strictSeatTypePrio),
        CFG_BOOL(kSeatTypeSufficientSeatType, grabSetting.seatTypePrio.sufficientSeatTypePrio),

        // 通用设置
        CFG_BOOL(kSettingAutoSyncServerTime, generalSetting.autoSyncServerTime),
        CFG_INT(kSettingDepartureEndHour, generalSetting.startTimeRange2),
        CFG_INT(kSettingDepartureStartHour, generalSetting.startTimeRange1),
        CFG_BOOL(kSettingFilterSameCityStation, generalSetting.filterSameCityStation),
        CFG_BOOL(kSettingCustomMusic, generalSetting.customMusic),
        CFG_STR(kSettingCustomMusicPath, generalSetting.customMusicPath),
        { kSettingMusicIndex,
          [](const ConfigData &d) -> QVariant { return QVariant(musicIndexFromPath(d.generalSetting.musicPath)); },
          [](ConfigData &d, const QVariant &v) {
              d.generalSetting.musicPath =
                  QStringLiteral("music/preset%1.mp3").arg(v.toInt());
          },
          false },
        CFG_BOOL(kSettingPlayMusic, generalSetting.playMusic),
        CFG_BOOL(kSettingStopAfterTime, generalSetting.stopAfterTime),
        CFG_STR(kSettingTimeServer, generalSetting.timeServer),

        // 车次优先级
        CFG_BOOL(kTicketPartialSubmit, grabSetting.ticketSetting.partialSubmit),
        CFG_INT(kTrainBeginHour, grabSetting.trainPrio.timeRange.beginHour),
        CFG_INT(kTrainBeginMinute, grabSetting.trainPrio.timeRange.beginMinute),
        CFG_INT(kTrainEndHour, grabSetting.trainPrio.timeRange.endHour),
        CFG_INT(kTrainEndMinute, grabSetting.trainPrio.timeRange.endMinute),
        CFG_BOOL(kTrainPreferD, grabSetting.trainPrio.preferDPrio),
        CFG_BOOL(kTrainPreferG, grabSetting.trainPrio.preferGPrio),
        CFG_BOOL(kTrainPreferTimeRange, grabSetting.trainPrio.preferTimeRangePrio),
        CFG_BOOL(kTrainStrictStartTime, grabSetting.trainPrio.strictStartTimePrio),
        CFG_BOOL(kTrainStrictTrain, grabSetting.trainPrio.strictTrainPrio),
        CFG_BOOL(kTrainSufficientTicket, grabSetting.trainPrio.sufficientTicketPrio),
        CFG_BOOL(kTrainTravelTimeShort, grabSetting.trainPrio.travelTimeShortPrio),

        // 通知：微信
        CFG_BOOL(kWxNotifyEnable, notifySetting.wxNotify.enable),
        CFG_BOOL(kWxNotifyKeepSendKey, notifySetting.wxNotify.keepSendKey),
        CFG_SECRET_STR(kWxNotifySendKey, notifySetting.wxNotify.sendKey),

        // 通知：Webhook
        CFG_BOOL(kWebhookNotifyEnable, notifySetting.webhookNotify.enable),
        CFG_STR(kWebhookNotifyFormat, notifySetting.webhookNotify.format),
        CFG_BOOL(kWebhookNotifyKeepUrl, notifySetting.webhookNotify.keepUrl),
        CFG_SECRET_STR(kWebhookNotifyUrl, notifySetting.webhookNotify.url),

        // UI 状态由 view 自管，ConfigData 不持有字段；绑定表登记这些键，
        // 明确声明「已注册但不属于领域模型」，保存时不会被整份搬运误写。
        { kMainWindowGeometry, nullptr, nullptr, false },
        { kMainWindowSplitter, nullptr, nullptr, false },
        { kMainWindowDetailColumns, nullptr, nullptr, false },
        { kMainWindowTableHeader, nullptr, nullptr, false },
        { kMainWindowLogVisible, nullptr, nullptr, false },
        { kMainWindowListVisible, nullptr, nullptr, false },
        { kMainWindowAutoRefresh, nullptr, nullptr, false },
        { kMainWindowAutoRefreshSeconds, nullptr, nullptr, false },
        { kSettingsDialogGeometry, nullptr, nullptr, false },
        { kSettingsDialogTabIndex, nullptr, nullptr, false },
    };
    return bindings;
}

const ConfigBinding *findConfigBinding(const QString &key)
{
    const QList<ConfigBinding> &bindings = configBindings();
    for (const ConfigBinding &binding : bindings) {
        if (key == QLatin1String(binding.key)) {
            return &binding;
        }
    }
    return nullptr;
}

QVariant normalizedDefaultOf(const ConfigBinding &binding, const QVariant &declaredDefault)
{
    if (!declaredDefault.isValid() || binding.set == nullptr || binding.get == nullptr) {
        return declaredDefault;
    }
    // 在临时模型上走一遍 set→get：抓票时刻的 "" 会变成 "00:00:00"，
    // 音乐下标、候补分钟下标等派生键也会回到 getter 的表示，可直接与 modelValue 比较。
    ConfigData probe;
    binding.set(probe, declaredDefault);
    return binding.get(probe);
}

#undef CFG_BOOL
#undef CFG_INT
#undef CFG_STR
#undef CFG_SECRET_STR
#undef CFG_MODE_FLAG

}
