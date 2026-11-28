#include "core/data/configdata.h"

#include "core/data/candidate_end_minutes.h"
#include "core/data/config_keys.h"
#include "core/data/config_store.h"

#include <QTime>

struct UserConfig &ConfigData::getUserConfig()
{
    return userConfig;
}

struct UserLoginInfo &ConfigData::getUserLoginInfo()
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

bool ConfigData::isTimeInRange(int hour, int minute) const
{
    int beginHour = grabSetting.trainPrio.timeRange.beginHour;
    int endHour = grabSetting.trainPrio.timeRange.endHour;
    if (hour >= beginHour && hour <= endHour) {
        int beginMinute = grabSetting.trainPrio.timeRange.beginMinute;
        int endMinute = grabSetting.trainPrio.timeRange.endMinute;
        if (hour == beginHour && hour == endHour) {
            return minute >= beginMinute && minute <= endMinute;
        } else if (hour == beginHour) {
            return minute >= beginMinute;
        } else if (hour == endHour) {
            return minute <= endMinute;
        } else {
            return true;
        }
    } else {
        return false;
    }
}

void ConfigData::loadFromStore()
{
    core::ConfigStore store;

    // 查询条件
    userConfig.staFromName = store.value(core::kQueryTicketFromStationName).toString();
    userConfig.staToName = store.value(core::kQueryTicketToStationName).toString();
    userConfig.tourDate = store.value(core::kQueryTicketTourDate).toString();

    // 抢票设置
    grabSetting.autoFrozenTrain = store.value(core::kGrabSettingAutoFrozenTrain).toBool();
    grabSetting.fixedTimeGrab = store.value(core::kGrabSettingGrabFixedTime).toBool();
    grabSetting.acceptNewTrain = store.value(core::kGrabSettingAcceptNewTrain).toBool();
    grabSetting.isStudent = store.value(core::kGrabSettingIsStudent).toBool();
    grabSetting.queryMidStation = store.value(core::kGrabSettingQueryMidStation).toBool();
    grabSetting.frozenSeconds = store.value(core::kGrabSettingFrozenSeconds).toInt();
    grabSetting.grabTicketDate = store.value(core::kGrabSettingGrabTicketDate).toString();
    grabSetting.grabIntervalSeconds = store.value(core::kGrabSettingGrabSeconds).toInt();
    grabSetting.newTrainStartHour = store.value(core::kGrabSettingNewTrainStartHour).toInt();
    grabSetting.newTrainEndHour = store.value(core::kGrabSettingNewTrainEndHour).toInt();

    if (store.value(core::kGrabSettingGrabCustom).toBool()) {
        grabSetting.grabMode = ECUSTOM;
    } else if (grabSetting.fixedTimeGrab) {
        grabSetting.grabMode = EFIXEDTIME;
    } else if (store.value(core::kGrabSettingGrabRandom).toBool()) {
        grabSetting.grabMode = ERANDOM;
    } else if (store.value(core::kGrabSettingGrabShort).toBool()) {
        grabSetting.grabMode = ESHORTINTERVAL;
    } else {
        // 长间隔/长短交叉两种模式界面已下掉，历史配置里残留的组合按默认模式处理。
        grabSetting.grabMode = ESHORTINTERVAL;
    }

    const QString timeText = store.value(core::kGrabSettingGrabTicketTime).toString();
    // 旧版本用 "hh:mm:ss"（12 小时制）写盘，这里两种格式都接受。
    QTime grabTime = QTime::fromString(timeText, QStringLiteral("HH:mm:ss"));
    if (!grabTime.isValid()) {
        grabTime = QTime::fromString(timeText, QStringLiteral("hh:mm:ss"));
    }
    if (grabTime.isValid()) {
        grabSetting.grabTicketHour = grabTime.hour();
        grabSetting.grabTicketMinute = grabTime.minute();
        grabSetting.grabTicketSecond = grabTime.second();
    }

    grabSetting.seatTypePrio.strictSeatTypePrio = store.value(core::kSeatTypeStrictSeatType).toBool();
    grabSetting.seatTypePrio.sufficientSeatTypePrio = store.value(core::kSeatTypeSufficientSeatType).toBool();
    grabSetting.seatTypePrio.priceLowSeatTypePrio = store.value(core::kSeatTypePriceLowSeatType).toBool();
    grabSetting.seatTypePrio.priceHighSeatTypePrio = store.value(core::kSeatTypePriceHighSeatType).toBool();
    grabSetting.seatTypePrio.priceLowSeatTypePrioWhensufficient = store.value(core::kSeatTypePriceLowSufficient).toBool();

    grabSetting.trainPrio.strictTrainPrio = store.value(core::kTrainStrictTrain).toBool();
    grabSetting.trainPrio.strictStartTimePrio = store.value(core::kTrainStrictStartTime).toBool();
    grabSetting.trainPrio.sufficientTicketPrio = store.value(core::kTrainSufficientTicket).toBool();
    grabSetting.trainPrio.travelTimeShortPrio = store.value(core::kTrainTravelTimeShort).toBool();
    grabSetting.trainPrio.preferGPrio = store.value(core::kTrainPreferG).toBool();
    grabSetting.trainPrio.preferDPrio = store.value(core::kTrainPreferD).toBool();
    grabSetting.trainPrio.preferTimeRangePrio = store.value(core::kTrainPreferTimeRange).toBool();
    grabSetting.trainPrio.timeRange.beginHour = store.value(core::kTrainBeginHour).toInt();
    grabSetting.trainPrio.timeRange.beginMinute = store.value(core::kTrainBeginMinute).toInt();
    grabSetting.trainPrio.timeRange.endHour = store.value(core::kTrainEndHour).toInt();
    grabSetting.trainPrio.timeRange.endMinute = store.value(core::kTrainEndMinute).toInt();

    grabSetting.ticketSetting.partialSubmit = store.value(core::kTicketPartialSubmit).toBool();

    // 候补设置
    const int endIndex = store.value(core::kCandidateSettingEndCandidateIndex).toInt();
    if (endIndex >= 0 && endIndex < core::candidateEndMinutes().size()) {
        candidateSetting.selectedEndCandidateMinutes = core::candidateEndMinutes().at(endIndex);
    }
    candidateSetting.isCandidate = store.value(core::kCandidateSettingCandidateTicket).toBool();
    candidateSetting.prioCandidate = store.value(core::kCandidateSettingPrioCandidate).toBool();
    candidateSetting.onlyCandidate = store.value(core::kCandidateSettingOnlyCandidate).toBool();
    candidateSetting.forceCandidate = store.value(core::kCandidateSettingForceCandidate).toBool();
    candidateSetting.acceptNoSeat = store.value(core::kCandidateSettingAcceptNoSeat).toBool();
    candidateSetting.acceptNewTrain = store.value(core::kCandidateSettingAcceptNewTrain).toBool();
    candidateSetting.extraCandidateDateEn = store.value(core::kCandidateSettingExtraDateEn).toBool();
    candidateSetting.extraCandidateDate2En = store.value(core::kCandidateSettingExtraDate2En).toBool();
    candidateSetting.extraCandidateDate = store.value(core::kCandidateSettingExtraDate).toString();
    candidateSetting.extraCandidateDate2 = store.value(core::kCandidateSettingExtraDate2).toString();
    candidateSetting.extraCandidateStartHour = store.value(core::kCandidateSettingExtraStartHour).toInt();
    candidateSetting.extraCandidateEndHour = store.value(core::kCandidateSettingExtraEndHour).toInt();

    // 通用设置
    generalSetting.autoSyncServerTime = store.value(core::kSettingAutoSyncServerTime).toBool();
    generalSetting.playMusic = store.value(core::kSettingPlayMusic).toBool();
    generalSetting.stopAfterTime = store.value(core::kSettingStopAfterTime).toBool();
    generalSetting.customMusic = store.value(core::kSettingCustomMusic).toBool();
    generalSetting.customMusicPath = store.value(core::kSettingCustomMusicPath).toString();
    generalSetting.timeServer = store.value(core::kSettingTimeServer).toString();
    generalSetting.musicPath = QStringLiteral("music/preset%1.mp3")
                                  .arg(store.value(core::kSettingMusicIndex).toInt());
    // 出发时间过滤：0..23 与 (start+1)..24，越界值直接夹回合法区间。
    generalSetting.startTimeRange1 = qBound(0, store.value(core::kSettingDepartureStartHour).toInt(), 23);
    generalSetting.startTimeRange2 =
        qBound(generalSetting.startTimeRange1 + 1,
               store.value(core::kSettingDepartureEndHour).toInt(), 24);
#ifdef HAS_CDN
    generalSetting.cdnEnable = store.value(core::kSettingCdnEnable).toBool();
#endif

    // 通知设置
    notifySetting.emailNotify.notifyEmailEnable = store.value(core::kEmailNotifyEmailNotifyEn).toBool();
    notifySetting.emailNotify.senderEmailAddress = store.value(core::kEmailNotifySenderMailDdress).toString();
    notifySetting.emailNotify.authCode = store.value(core::kEmailNotifyAuthCode).toString();
    notifySetting.emailNotify.emailServer = store.value(core::kEmailNotifyEmailServer).toString();
    notifySetting.emailNotify.emailPort = static_cast<quint16>(store.value(core::kEmailNotifyEmailPort).toInt());
    notifySetting.emailNotify.enableSsl = store.value(core::kEmailNotifyEmailEnableSsl).toBool();
    notifySetting.emailNotify.keepAuthCode = store.value(core::kEmailNotifyKeepAuthCode).toBool();
    notifySetting.emailNotify.advanceMode = store.value(core::kEmailNotifyAdvanceMode).toBool();
    notifySetting.emailNotify.receiverEmailAddress.clear();
    const QString receivers = store.value(core::kEmailNotifyReceiverMailAddress).toString();
    for (const QString &addr : receivers.split(QLatin1Char(','))) {
        const QString trimmed = addr.trimmed();
        if (!trimmed.isEmpty()) {
            notifySetting.emailNotify.receiverEmailAddress.append(trimmed);
        }
    }

    notifySetting.wxNotify.enable = store.value(core::kWxNotifyEnable).toBool();
    notifySetting.wxNotify.keepSendKey = store.value(core::kWxNotifyKeepSendKey).toBool();
    notifySetting.wxNotify.sendKey = store.value(core::kWxNotifySendKey).toString();

    // 支付设置
    paySetting.activePay = store.value(core::kPaySettingActivePay).toBool();
    paySetting.payMethod = static_cast<enum PayMethodE>(store.value(core::kPaySettingPayMethod).toInt());
}
