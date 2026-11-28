#ifndef CORE_DATA_CONFIG_KEYS_H
#define CORE_DATA_CONFIG_KEYS_H

// 配置键只在这里出现一次。读写配置一律用这些常量，不要再在手写 QSettings 的地方
// 直接写字符串：拼错的键不会报错，只会静默读到默认值。
namespace core {
constexpr const char *kCandidateSettingAcceptNewTrain = "candidate_setting/accept_new_train";
constexpr const char *kCandidateSettingAcceptNoSeat = "candidate_setting/accept_no_seat";
constexpr const char *kCandidateSettingCandidateTicket = "candidate_setting/candidate_ticket";
constexpr const char *kCandidateSettingEndCandidateIndex = "candidate_setting/end_candidate_index";
constexpr const char *kCandidateSettingExtraDate = "candidate_setting/extra_date";
constexpr const char *kCandidateSettingExtraDate2 = "candidate_setting/extra_date2";
constexpr const char *kCandidateSettingExtraDate2En = "candidate_setting/extra_date2_en";
constexpr const char *kCandidateSettingExtraDateEn = "candidate_setting/extra_date_en";
constexpr const char *kCandidateSettingExtraEndHour = "candidate_setting/extra_end_hour";
constexpr const char *kCandidateSettingExtraStartHour = "candidate_setting/extra_start_hour";
constexpr const char *kCandidateSettingForceCandidate = "candidate_setting/force_candidate";
constexpr const char *kCandidateSettingOnlyCandidate = "candidate_setting/only_candidate";
constexpr const char *kCandidateSettingPrioCandidate = "candidate_setting/prio_candidate";
constexpr const char *kCdnMainCdn = "cdn/main_cdn";
constexpr const char *kEmailNotifyAdvanceMode = "email_notify/advance_mode";
constexpr const char *kEmailNotifyAuthCode = "email_notify/auth_code";
constexpr const char *kEmailNotifyEmailEnableSsl = "email_notify/email_enable_ssl";
constexpr const char *kEmailNotifyEmailNotifyEn = "email_notify/email_notify_en";
constexpr const char *kEmailNotifyEmailPort = "email_notify/email_port";
constexpr const char *kEmailNotifyEmailServer = "email_notify/email_server";
constexpr const char *kEmailNotifyKeepAuthCode = "email_notify/keep_auth_code";
constexpr const char *kEmailNotifyReceiverMailAddress = "email_notify/receiver_mail_address";
constexpr const char *kEmailNotifySenderDomain = "email_notify/sender_domain";
constexpr const char *kEmailNotifySenderMailDdress = "email_notify/sender_mail_ddress";
constexpr const char *kGrabSettingAcceptNewTrain = "grab_setting/accept_new_train";
constexpr const char *kGrabSettingAutoFrozenTrain = "grab_setting/auto_frozen_train";
constexpr const char *kGrabSettingExtraStartHour = "grab_setting/extra_start_hour";
constexpr const char *kGrabSettingFrozenSeconds = "grab_setting/frozen_seconds";
constexpr const char *kGrabSettingGrabCustom = "grab_setting/grab_custom";
constexpr const char *kGrabSettingGrabFixedTime = "grab_setting/grab_fixed_time";
constexpr const char *kGrabSettingGrabLong = "grab_setting/grab_long";
constexpr const char *kGrabSettingGrabRandom = "grab_setting/grab_random";
constexpr const char *kGrabSettingGrabSeconds = "grab_setting/grab_seconds";
constexpr const char *kGrabSettingGrabShort = "grab_setting/grab_short";
constexpr const char *kGrabSettingGrabShortLong = "grab_setting/grab_short_long";
constexpr const char *kGrabSettingGrabTicketDate = "grab_setting/grab_ticket_date";
constexpr const char *kGrabSettingGrabTicketTime = "grab_setting/grab_ticket_time";
constexpr const char *kGrabSettingIsStudent = "grab_setting/is_student";
constexpr const char *kGrabSettingNewTrainEndHour = "grab_setting/new_train_end_hour";
constexpr const char *kGrabSettingNewTrainStartHour = "grab_setting/new_train_start_hour";
constexpr const char *kGrabSettingQueryMidStation = "grab_setting/query_mid_station";
constexpr const char *kLoginKeepPasswd = "login/keep_passwd";
constexpr const char *kLoginPasswd = "login/passwd";
constexpr const char *kLoginUsername = "login/username";
constexpr const char *kPaySettingActivePay = "pay_setting/active_pay";
constexpr const char *kPaySettingPayMethod = "pay_setting/pay_method";
constexpr const char *kQueryTicketFromStationName = "query_ticket/from_station_name";
constexpr const char *kQueryTicketToStationName = "query_ticket/to_station_name";
constexpr const char *kQueryTicketTourDate = "query_ticket/tour_date";
constexpr const char *kSeatTypePriceHighSeatType = "seat_type/price_high_seat_type";
constexpr const char *kSeatTypePriceLowSeatType = "seat_type/price_low_seat_type";
constexpr const char *kSeatTypePriceLowSufficient = "seat_type/price_low_sufficient";
constexpr const char *kSeatTypeSelectedSeatType = "seat_type/selected_seat_type";
constexpr const char *kSeatTypeStrictSeatType = "seat_type/strict_seat_type";
constexpr const char *kSeatTypeSufficientSeatType = "seat_type/sufficient_seat_type";
constexpr const char *kSettingAutoSyncServerTime = "setting/auto_sync_server_time";
constexpr const char *kSettingCdnEnable = "setting/cdn_enable";
constexpr const char *kSettingCustomMusic = "setting/custom_music";
constexpr const char *kSettingCustomMusicPath = "setting/custom_music_path";
constexpr const char *kSettingMusicIndex = "setting/music_index";
constexpr const char *kSettingPlayMusic = "setting/play_music";
constexpr const char *kSettingStopAfterTime = "setting/stop_after_time";
constexpr const char *kSettingTimeServer = "setting/timeServer";
constexpr const char *kTicketPartialSubmit = "ticket/partial_submit";
constexpr const char *kTrainBeginHour = "train/begin_hour";
constexpr const char *kTrainBeginMinute = "train/begin_minute";
constexpr const char *kTrainEndHour = "train/end_hour";
constexpr const char *kTrainEndMinute = "train/end_minute";
constexpr const char *kTrainPreferD = "train/prefer_d";
constexpr const char *kTrainPreferDef = "train/prefer_def";
constexpr const char *kTrainPreferG = "train/prefer_g";
constexpr const char *kTrainPreferTimeRange = "train/prefer_time_range";
constexpr const char *kTrainStrictStartTime = "train/strict_start_time";
constexpr const char *kTrainStrictTrain = "train/strict_train";
constexpr const char *kTrainSufficientTicket = "train/sufficient_ticket";
constexpr const char *kTrainTravelTimeShort = "train/travel_time_short";
constexpr const char *kWxNotifyEnable = "wx_notify/enable";
constexpr const char *kWxNotifyKeepSendKey = "wx_notify/keep_send_key";
constexpr const char *kWxNotifySendKey = "wx_notify/send_key";
}

#endif // CORE_DATA_CONFIG_KEYS_H
