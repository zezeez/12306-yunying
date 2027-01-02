#include "core/config/config_schema.h"

#include "core/config/config_keys.h"
#include "core/domain/grab_setting.h"
#include "core/domain/notify_setting.h"
#include "core/domain/pay_setting.h"
#include "core/domain/literals.h"

#include <QDateTime>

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
        { kCandidateSettingExtraEndHour, ConfigValueType::Int, QVariant(24) },
        { kCandidateSettingExtraStartHour, ConfigValueType::Int, QVariant(0) },
        { kCandidateSettingForceCandidate, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingOnlyCandidate, ConfigValueType::Bool, QVariant(false) },
        { kCandidateSettingPrioCandidate, ConfigValueType::Bool, QVariant(false) },
        { kCdnProxyEnabled, ConfigValueType::Bool, QVariant(false) },
        { kCdnProxyIpList, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kCdnProxySelectedIp, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kCdnProxyPort, ConfigValueType::Int, QVariant(8899) },
        { kCdnDnsRegion, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kCdnDnsMode, ConfigValueType::String, QVariant(QString::fromLatin1("ecs")) },
        { kEmailNotifyAdvanceMode, ConfigValueType::Bool, QVariant(false) },
        { kEmailNotifyAuthCode, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kEmailNotifyEmailEnableSsl, ConfigValueType::Bool, QVariant(true) },
        { kEmailNotifyEmailNotifyEn, ConfigValueType::Bool, QVariant(false) },
        { kEmailNotifyEmailPort, ConfigValueType::Int, QVariant(465) },
        { kEmailNotifyEmailServer, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kEmailNotifyKeepAuthCode, ConfigValueType::Bool, QVariant(true) },
        { kEmailNotifyReceiverMailAddress, ConfigValueType::StringList, QVariant(QStringList()) },
        { kEmailNotifySenderMailDdress, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kGrabSettingAcceptNewTrain, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingAutoFrozenTrain, ConfigValueType::Bool, QVariant(true) },
        // 快速提交：默认关闭，保留 checkUser 预检与 getQueueCount 余票信息。
        { kGrabSettingFastSubmit, ConfigValueType::Bool, QVariant(false) },
        // 定时抢票优化：0 不提前 / 1 提前 1/2 RTT / 2 提前 1/4 RTT。
        { kGrabSettingFixedTimeOptimize, ConfigValueType::Int, QVariant(int(EGRABTIMEOPTIMIZENONE)) },
        { kGrabSettingFrozenSeconds, ConfigValueType::Int, QVariant(120) },
        { kGrabSettingGrabCustom, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingGrabFixedTime, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingGrabMode, ConfigValueType::Int, QVariant(int(ESHORTINTERVAL)) },
        { kGrabSettingGrabRandom, ConfigValueType::Bool, QVariant(false) },
        { kGrabSettingGrabSeconds, ConfigValueType::Int, QVariant(3) },
        { kGrabSettingGrabShort, ConfigValueType::Bool, QVariant(true) },
        { kGrabSettingGrabTicketDate, ConfigValueType::String, QVariant(QString::fromLatin1("0")) },
        { kGrabSettingGrabTicketTime, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kGrabSettingNewTrainEndHour, ConfigValueType::Int, QVariant(24) },
        { kGrabSettingNewTrainStartHour, ConfigValueType::Int, QVariant(0) },
        { kGrabSettingQueryMidStation, ConfigValueType::Bool, QVariant(false) },
        // 静音车厢席位偏好：0 默认 / 1 分配静音车厢 / 2 不分配静音车厢。
        // 与官网 quitecar 单选组同序（官网 value 分别是 J / F，未选中兜底 0）。
        { kGrabSettingSilentCarMode, ConfigValueType::Int, QVariant(int(ESILENTCARNONE)) },
        { kLoginKeepPasswd, ConfigValueType::Bool, QVariant(false) },
        { kLoginPasswd, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kLoginUsername, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kPaySettingActivePay, ConfigValueType::Bool, QVariant(false) },
        { kPaySettingPayMethod, ConfigValueType::Int, QVariant(0) },
        { kQueryTicketAnonymousQuery, ConfigValueType::Bool, QVariant(false) },
        { kQueryTicketFromStationName, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kQueryTicketToStationName, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kQueryTicketTourDate, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kSeatTypePriceHighSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSeatTypePriceLowSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSeatTypePriceLowSufficient, ConfigValueType::Bool, QVariant(true) },
        { kSeatTypeSelectedSeatType, ConfigValueType::StringList, QVariant(QStringList()) },
        { kSeatTypeStrictSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSeatTypeSufficientSeatType, ConfigValueType::Bool, QVariant(false) },
        { kSettingAutoSyncServerTime, ConfigValueType::Bool, QVariant(false) },
        { kSettingDepartureEndHour, ConfigValueType::Int, QVariant(24) },
        { kSettingDepartureStartHour, ConfigValueType::Int, QVariant(0) },
        { kSettingFilterSameCityStation, ConfigValueType::Bool, QVariant(false) },
        { kSettingCustomMusic, ConfigValueType::Bool, QVariant(false) },
        { kSettingCustomMusicPath, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kSettingMusicIndex, ConfigValueType::Int, QVariant(0) },
        { kSettingPlayMusic, ConfigValueType::Bool, QVariant(true) },
        { kSettingStopAfterTime, ConfigValueType::Bool, QVariant(true) },
        { kSettingTimeServer, ConfigValueType::String, QVariant(QString::fromLatin1("ntp1.nim.ac.cn")) },
        { kTicketPartialSubmit, ConfigValueType::Bool, QVariant(true) },
        { kTrainBeginHour, ConfigValueType::Int, QVariant(8) },
        { kTrainBeginMinute, ConfigValueType::Int, QVariant(0) },
        { kTrainEndHour, ConfigValueType::Int, QVariant(12) },
        { kTrainEndMinute, ConfigValueType::Int, QVariant(0) },
        { kTrainPreferD, ConfigValueType::Bool, QVariant(false) },
        { kTrainPreferG, ConfigValueType::Bool, QVariant(false) },
        { kTrainPreferTimeRange, ConfigValueType::Bool, QVariant(false) },
        { kTrainStrictStartTime, ConfigValueType::Bool, QVariant(false) },
        { kTrainStrictTrain, ConfigValueType::Bool, QVariant(false) },
        { kTrainSufficientTicket, ConfigValueType::Bool, QVariant(true) },
        { kTrainTravelTimeShort, ConfigValueType::Bool, QVariant(false) },
        { kWxNotifyEnable, ConfigValueType::Bool, QVariant(false) },
        { kWxNotifyKeepSendKey, ConfigValueType::Bool, QVariant(true) },
        { kWxNotifySendKey, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        { kWebhookNotifyEnable, ConfigValueType::Bool, QVariant(false) },
        { kWebhookNotifyFormat, ConfigValueType::String, QVariant(QString::fromLatin1("generic")) },
        { kWebhookNotifyKeepUrl, ConfigValueType::Bool, QVariant(true) },
        { kWebhookNotifyUrl, ConfigValueType::String, QVariant(QString::fromLatin1("")) },
        // UI 状态键。ByteArray 保存 QMainWindow/QHeaderView 的二进制状态，
        // 老版本写下的 QSettings 值可直接复用（键路径与旧 group/key 一致）。
        { kMainWindowGeometry, ConfigValueType::ByteArray, QVariant(QByteArray()) },
        { kMainWindowSplitter, ConfigValueType::ByteArray, QVariant(QByteArray()) },
        { kMainWindowDetailColumns, ConfigValueType::Bool, QVariant(false) },
        { kMainWindowTableHeader, ConfigValueType::ByteArray, QVariant(QByteArray()) },
        { kMainWindowLogVisible, ConfigValueType::Bool, QVariant(true) },
        { kMainWindowListVisible, ConfigValueType::Bool, QVariant(true) },
        { kMainWindowAutoRefresh, ConfigValueType::Bool, QVariant(false) },
        { kMainWindowAutoRefreshSeconds, ConfigValueType::Int, QVariant(15) },
        { kSettingsDialogGeometry, ConfigValueType::ByteArray, QVariant(QByteArray()) },
        { kSettingsDialogTabIndex, ConfigValueType::Int, QVariant(0) },
        // 外观主题。缺省 light 保持既有外观；写入必须先在此登记，
        // 否则 ConfigService 会以「未声明键」拒绝写入。
        { kAppearanceTheme, ConfigValueType::String, QVariant(QString::fromLatin1("light")) },
        { kAppearanceTopGradient, ConfigValueType::String, QVariant(QString::fromLatin1("none")) },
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

QVariant effectiveDefaultValue(const ConfigField &field)
{
    if (field.defaultValue.isValid()) {
        return field.defaultValue;
    }
    // 目前只有两个候补额外日期是动态默认（当天）。集中在这里计算，
    // 不让 value()/saveToStore()/remove() 各自拼一份 "yyyy-MM-dd"。
    const QString key = QLatin1String(field.key);
    if (key == QLatin1String(kCandidateSettingExtraDate) ||
        key == QLatin1String(kCandidateSettingExtraDate2)) {
        return QVariant(QDateTime::currentDateTime().toString(_("yyyy-MM-dd")));
    }
    return QVariant();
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
    case ConfigValueType::ByteArray:
        return _("bytearray");
    }
    return _("unknown");
}

}
