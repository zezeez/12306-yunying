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
constexpr const char *kCdnProxyEnabled = "cdn_proxy/enabled";
constexpr const char *kCdnProxyIpList = "cdn_proxy/ip_list";
// 下拉单选框当前选中的 CDN 节点；真正投递给 cdnproxy 的唯一 IP 来源。
constexpr const char *kCdnProxySelectedIp = "cdn_proxy/selected_ip";
constexpr const char *kCdnProxyPort = "cdn_proxy/port";
// CDN 地域选择：cdn_dns_regions.h 的 key（31 省）；空串回退首项北京。
constexpr const char *kCdnDnsRegion = "cdn_proxy/dns_region";
// CDN 节点解析模式：ecs（默认，带 ECS 的 UDP DNS）/ httpdns（备选，HTTP 80 接口）。
constexpr const char *kCdnDnsMode = "cdn_proxy/dns_mode";
constexpr const char *kEmailNotifyAdvanceMode = "email_notify/advance_mode";
constexpr const char *kEmailNotifyAuthCode = "email_notify/auth_code";
constexpr const char *kEmailNotifyEmailEnableSsl = "email_notify/email_enable_ssl";
constexpr const char *kEmailNotifyEmailNotifyEn = "email_notify/email_notify_en";
constexpr const char *kEmailNotifyEmailPort = "email_notify/email_port";
constexpr const char *kEmailNotifyEmailServer = "email_notify/email_server";
constexpr const char *kEmailNotifyKeepAuthCode = "email_notify/keep_auth_code";
constexpr const char *kEmailNotifyReceiverMailAddress = "email_notify/receiver_mail_address";
constexpr const char *kEmailNotifySenderMailDdress = "email_notify/sender_mail_ddress";
constexpr const char *kGrabSettingAcceptNewTrain = "grab_setting/accept_new_train";
constexpr const char *kGrabSettingAutoFrozenTrain = "grab_setting/auto_frozen_train";
// 快速提交：开新一轮跳过 checkUser 直接提交订单，后续跳过 getQueueCount 直接确认。
constexpr const char *kGrabSettingFastSubmit = "grab_setting/fast_submit";
// 定时抢票优化：直接存 enum GRABTIMEOPTIMIZEE（0 不提前 / 1 提前 1/2 RTT / 2 提前 1/4 RTT）。
constexpr const char *kGrabSettingFixedTimeOptimize = "grab_setting/fixed_time_optimize";
constexpr const char *kGrabSettingFrozenSeconds = "grab_setting/frozen_seconds";
constexpr const char *kGrabSettingGrabCustom = "grab_setting/grab_custom";
constexpr const char *kGrabSettingGrabFixedTime = "grab_setting/grab_fixed_time";
// 刷票模式的唯一真相：直接存 enum GRABTICKETMODEE。旧版本只有 grab_custom/random/short
// 三个布尔，loadFromStore 仅在缺少本键时用它们迁移一次。
constexpr const char *kGrabSettingGrabMode = "grab_setting/grab_mode";
constexpr const char *kGrabSettingGrabRandom = "grab_setting/grab_random";
constexpr const char *kGrabSettingGrabSeconds = "grab_setting/grab_seconds";
constexpr const char *kGrabSettingGrabShort = "grab_setting/grab_short";
constexpr const char *kGrabSettingGrabTicketDate = "grab_setting/grab_ticket_date";
constexpr const char *kGrabSettingGrabTicketTime = "grab_setting/grab_ticket_time";
constexpr const char *kGrabSettingNewTrainEndHour = "grab_setting/new_train_end_hour";
constexpr const char *kGrabSettingNewTrainStartHour = "grab_setting/new_train_start_hour";
constexpr const char *kGrabSettingQueryMidStation = "grab_setting/query_mid_station";
// 静音车厢席位偏好：直接存 enum SILENTCARMODEE（0 默认 / 1 分配 / 2 不分配），
// 下单时映射成官网的 is_jy（0 不表态 / J 分配 / F 不分配），
// 见 net/orderflow/orderflowcontroller_requests.cpp。
constexpr const char *kGrabSettingSilentCarMode = "grab_setting/silent_car_mode";
constexpr const char *kLoginKeepPasswd = "login/keep_passwd";
constexpr const char *kLoginPasswd = "login/passwd";
constexpr const char *kLoginUsername = "login/username";
constexpr const char *kPaySettingActivePay = "pay_setting/active_pay";
constexpr const char *kPaySettingPayMethod = "pay_setting/pay_method";
constexpr const char *kQueryTicketAnonymousQuery = "query_ticket/anonymous_query";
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
constexpr const char *kSettingDepartureEndHour = "setting/departure_end_hour";
constexpr const char *kSettingDepartureStartHour = "setting/departure_start_hour";
// 过滤同城站：只影响余票表格显示，不参与抢票选车。
constexpr const char *kSettingFilterSameCityStation = "setting/filter_same_city_station";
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
// 键名沿用历史命名，避免已有配置失效：prefer_g 是 X/G 优先，prefer_d 是 T/K 优先。
constexpr const char *kTrainPreferD = "train/prefer_d";
constexpr const char *kTrainPreferG = "train/prefer_g";
constexpr const char *kTrainPreferTimeRange = "train/prefer_time_range";
constexpr const char *kTrainStrictStartTime = "train/strict_start_time";
constexpr const char *kTrainStrictTrain = "train/strict_train";
constexpr const char *kTrainSufficientTicket = "train/sufficient_ticket";
constexpr const char *kTrainTravelTimeShort = "train/travel_time_short";
constexpr const char *kWxNotifyEnable = "wx_notify/enable";
constexpr const char *kWxNotifyKeepSendKey = "wx_notify/keep_send_key";
constexpr const char *kWxNotifySendKey = "wx_notify/send_key";
constexpr const char *kWebhookNotifyEnable = "webhook_notify/enable";
constexpr const char *kWebhookNotifyFormat = "webhook_notify/format";
constexpr const char *kWebhookNotifyKeepUrl = "webhook_notify/keep_url";
constexpr const char *kWebhookNotifyUrl = "webhook_notify/url";

// UI 状态也必须有注册键。键名保留既有 QSettings group/key 路径，
// 老用户配置无需迁移；view 只经 ConfigService 读写，不再各自构造 QSettings。
constexpr const char *kMainWindowGeometry = "MainWindow/geometry";
constexpr const char *kMainWindowSplitter = "MainWindow/splitter";
constexpr const char *kMainWindowDetailColumns = "MainWindow/detailColumns";
constexpr const char *kMainWindowTableHeader = "MainWindow/tableHeader";
constexpr const char *kMainWindowLogVisible = "MainWindow/logVisible";
constexpr const char *kMainWindowListVisible = "MainWindow/listVisible";
constexpr const char *kMainWindowAutoRefresh = "MainWindow/autoRefresh";
constexpr const char *kMainWindowAutoRefreshSeconds = "MainWindow/autoRefreshSeconds";
constexpr const char *kSettingsDialogGeometry = "SettingsDialog/geometry";
constexpr const char *kSettingsDialogTabIndex = "SettingsDialog/tabIndex";
// 外观主题（light/dark/system）。键路径与 app::theme::modeSettingKey 一致。
constexpr const char *kAppearanceTheme = "Appearance/Theme";
// 顶栏渐变预设（String，取值见 app::theme::topGradientPresets，缺省 none=默认背景）。
constexpr const char *kAppearanceTopGradient = "Appearance/TopGradient";
}

#endif // CORE_DATA_CONFIG_KEYS_H
