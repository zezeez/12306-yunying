#include "core/data/config_schema.h"

#include "core/data/config_keys.h"
#include "core/domain/literals.h"

namespace core {

const QList<ConfigField> &configFields()
{
    // 键、类型、默认值只有这一份声明；读写都经过 ConfigStore 校验。
    static const QList<ConfigField> fields = {
        { kCandidateSettingAcceptNewTrain, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingAcceptNoSeat, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingCandidateTicket, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingEndCandidateIndex, ConfigValueType::Int, QVariant(3) },
        { kCandidateSettingExtraDate, ConfigValueType::String, QVariant() }, // 动态默认：当天日期
        { kCandidateSettingExtraDate2, ConfigValueType::String, QVariant() }, // 动态默认：当天日期
        { kCandidateSettingExtraDate2En, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingExtraDateEn, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingExtraEndHour, ConfigValueType::Int, QVariant(1) },
        { kCandidateSettingExtraStartHour, ConfigValueType::Int, QVariant(0) },
        { kCandidateSettingForceCandidate, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingOnlyCandidate, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingPrioCandidate, ConfigValueType::Bool, QVariant(false) },
        { kCdnMainCdn, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kEmailNotifyAdvanceMode, ConfigValueType::Bool, QVariant(false) },
        { kEmailNotifyAuthCode, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kEmailNotifyEmailEnableSsl, ConfigValueType::Bool, QVariant(true) },
        { kEmailNotifyEmailNotifyEn, ConfigValueType::Bool, QVariant(false) },
        { kEmailNotifyEmailPort, ConfigValueType::Int, QVariant(465) },
        { kEmailNotifyEmailServer, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kEmailNotifyKeepAuthCode, ConfigValueType::Bool, QVariant(true) },
        { kEmailNotifyReceiverMailAddress, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kEmailNotifySenderDomain, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kEmailNotifySenderMailDdress, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kGrabSettingAcceptNewTrain, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingAutoFrozenTrain, ConfigValueType::Bool, QVariant(true) },
        { kGrabSettingExtraStartHour, ConfigValueType::Int, QVariant(0) },
        { kGrabSettingFrozenSeconds, ConfigValueType::Int, QVariant(120) },
        { kGrabSettingGrabCustom, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingGrabFixedTime, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingGrabLong, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingGrabRandom, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingGrabSeconds, ConfigValueType::Int, QVariant(3) },
        { kGrabSettingGrabShort, ConfigValueType::Bool, QVariant(true) },
        { kGrabSettingGrabShortLong, ConfigValueType::Bool, QVariant(true) },
        { kGrabSettingGrabTicketDate, ConfigValueType::String, QVariant(QString::fromLatin1("0")) },
        { kGrabSettingGrabTicketTime, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kGrabSettingIsStudent, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingNewTrainEndHour, ConfigValueType::Int, QVariant(24) },
        { kGrabSettingNewTrainStartHour, ConfigValueType::Int, QVariant(0) },
        { kGrabSettingQueryMidStation, ConfigValueType::Bool, QVariant(false) },
        { kLoginKeepPasswd, ConfigValueType::Bool, QVariant(false) },
        { kLoginPasswd, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kLoginUsername, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kPaySettingActivePay, ConfigValueType::Bool, QVariant(false) },
        { kPaySettingPayMethod, ConfigValueType::Int, QVariant(0) },
        { kQueryTicketFromStationName, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kQueryTicketToStationName, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kQueryTicketTourDate, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kSeatTypePriceHighSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSeatTypePriceLowSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSeatTypePriceLowSufficient, ConfigValueType::Bool, QVariant(true) },
        { kSeatTypeSelectedSeatType, ConfigValueType::StringList, QVariant(QStringList()) },
        { kSeatTypeStrictSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSeatTypeSufficientSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSettingAutoSyncServerTime, ConfigValueType::Bool, QVariant(true) },
        { kSettingCdnEnable, ConfigValueType::Bool, QVariant(false) },
        { kSettingCustomMusic, ConfigValueType::Bool, QVariant(false) },
        { kSettingCustomMusicPath, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kSettingMusicIndex, ConfigValueType::Int, QVariant(0) },
        { kSettingPlayMusic, ConfigValueType::Bool, QVariant(true) },
        { kSettingStopAfterTime, ConfigValueType::Bool, QVariant(true) },
        { kSettingTimeServer, ConfigValueType::String, QVariant(QString::fromLatin1("ntp1.nim.ac.cn")) },
        { kTicketPartialSubmit, ConfigValueType::Bool, QVariant(false) },
        { kTrainBeginHour, ConfigValueType::Int, QVariant(8) },
        { kTrainBeginMinute, ConfigValueType::Int, QVariant(0) },
        { kTrainEndHour, ConfigValueType::Int, QVariant(12) },
        { kTrainEndMinute, ConfigValueType::Int, QVariant(0) },
        { kTrainPreferD, ConfigValueType::Bool, QVariant(false) },
        { kTrainPreferDef, ConfigValueType::Bool, QVariant(true) },
        { kTrainPreferG, ConfigValueType::Bool, QVariant(false) },
        { kTrainPreferTimeRange, ConfigValueType::Bool, QVariant(false) },
        { kTrainStrictStartTime, ConfigValueType::Bool, QVariant(false) },
        { kTrainStrictTrain, ConfigValueType::Bool, QVariant(false) },
        { kTrainSufficientTicket, ConfigValueType::Bool, QVariant(true) },
        { kTrainTravelTimeShort, ConfigValueType::Bool, QVariant(false) },
        { kWxNotifyEnable, ConfigValueType::Bool, QVariant(false) },
        { kWxNotifyKeepSendKey, ConfigValueType::Bool, QVariant(true) },
        { kWxNotifySendKey, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
    };
    return fields;
}

const ConfigField *findConfigField(const QString &key)
{
    const QList<ConfigField> &fields = configFields();
    for (const ConfigField &field : fields) {
        if (key == QLatin1String(field.key)) {
            return &field;
        }
    }
    return nullptr;
}

QString configTypeName(ConfigValueType type)
{
    switch (type) {
    case ConfigValueType::Bool:
        return _("bool");
    case ConfigValueType::Int:
        return _("int");
    case ConfigValueType::String:
        return _("string");
    case ConfigValueType::StringList:
        return _("stringlist");
    }
    return _("unknown");
}

}
