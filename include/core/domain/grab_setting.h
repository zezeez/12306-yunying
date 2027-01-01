#ifndef CORE_DOMAIN_GRAB_SETTING_H
#define CORE_DOMAIN_GRAB_SETTING_H

#include <QString>
#include <QVector>

// 抢票策略：席别优先级、车次优先级、候补策略与轮询节奏。
//
// 全部是"用户想要什么"，与界面状态无关，也与协议无关。
//
// 这里只放**配置**。运行时才会产生的"本轮选了谁、选了哪个席别"不属于配置：
// 它随每一轮订单/候补变化，由各自的上下文冻结（见 core/orderflow/flow_context.h）。
// 失效场景：这里挂着 selectedPassenger / selectedDjPassenger / seatTypeCode 三个字段，
// 全仓从来没人写它们，whatsSelect 却照着读——于是"账号里有受让人"时
// 判断恒为 false，下单参数不反映真实选择。

// 刷票的「轮询节奏」策略，与「按时刻触发」的 grab_fixed_time 完全无关。
// 数值即落盘格式，不能重排：4 是历史值 EFIXEDTIME（旧名字同时被误读成
// “按时刻抢票”，因此改名），5 是自定义秒数。
enum GRABTICKETMODEE {
    ESHORTINTERVAL = 0,
    ELONGINTERVAL = 1,   // 历史值，已下线；仅用于旧配置兼容
    ESHORTANDLONG = 2,   // 历史值，已下线；仅用于旧配置兼容
    ERANDOM = 3,
    EFASTINTERVAL = 4,   // 1 秒轮询；连续 15 次后本轮回落到默认间隔，不改配置
    ECUSTOM = 5
};

// 静音车厢席位偏好。数值即落盘格式，不能重排。
//
// 取值依据是官网确认订单页（otn/confirmPassenger/initDc）的原始模板：
// 静音车厢板块 `jy_divnew` 里两个同 name="quitecar" 的复选框——
// value="J" 请优先为我分配“静音车厢”席位
// value="F" 请不要为我分配“静音车厢”席位
// 页面脚本提交订单时取 `$("input[name='quitecar']:checked").val || "0"`，
// 两个都不勾时兜底成 "0"。所以本枚举与官网 quitecar 组同序：
// 0=不表态，1=分配(J)，2=不分配(F)。
//
// 官网旧版页面（isShowMute=='N'）只有一个 `.seat-jy` 复选框，提交 is_jy=Y/N；
// 那是同一功能的旧编码，与本枚举无关：12306 于 2026-12-01 上线的正是新单选组。
enum SILENTCARMODEE {
    ESILENTCARNONE = 0,   // 默认：不表态（官网提交 "0"，由系统自行分配）
    ESILENTCARPREFER = 1, // 分配静音车厢（优先）→ 官网 "J"
    ESILENTCARAVOID = 2   // 不分配静音车厢（避开）→ 官网 "F"
};

// 定时抢票优化：按平均时延 RTT 的比例在设定时刻前提前发起首轮查询。
// 数值即落盘格式，不能重排；只影响定时排队的首轮查询，不改变刷票模式。
enum GRABTIMEOPTIMIZEE {
    EGRABTIMEOPTIMIZENONE = 0,       // 默认：到点才发首轮查询
    EGRABTIMEOPTIMIZEHALFRTT = 1,    // 提前 1/2 RTT
    EGRABTIMEOPTIMIZEQUARTERRTT = 2  // 提前 1/4 RTT
};

struct SeatTypePrioSetting {
    bool strictSeatTypePrio = false;
    bool sufficientSeatTypePrio = false;
    bool priceLowSeatTypePrio = false;
    bool priceHighSeatTypePrio = false;
    bool priceLowSeatTypePrioWhensufficient = true;
};

struct TimeRange {
    int beginHour = 8;
    int beginMinute = 0;
    int endHour = 12;
    int endMinute = 0;
};

struct TrainPrioSetting {
    bool strictTrainPrio = false;
    bool strictStartTimePrio = false;
    bool sufficientTicketPrio = true;
    bool travelTimeShortPrio = false;
    // 字段名沿用历史命名：preferGPrio 是 X/G 优先，preferDPrio 是 T/K 优先。
    bool preferGPrio = false;
    bool preferDPrio = false;
    bool preferTimeRangePrio = false;
    struct TimeRange timeRange;
};

struct TicketSetting {
    bool partialSubmit = true;
};

struct CandidateSetting {
    int selectedEndCandidateMinutes = 180;
    int endCandidateMinutes = 0;
    bool isCandidate = false;
    bool prioCandidate = false;
    bool onlyCandidate = false;
    bool forceCandidate = false;
    bool acceptNoSeat = false;
    bool acceptNewTrain = false;
    bool extraCandidateDateEn = false;
    bool extraCandidateDate2En = false;
    QString extraCandidateDate;
    QString extraCandidateDate2;
    int extraCandidateStartHour = 0;
    // 与抢票页默认增开列车时段 0-24 点保持一致（原默认 1 导致只接受 00-01 点增开车）。
    int extraCandidateEndHour = 24;
};

struct GrabTicketSetting {
    struct SeatTypePrioSetting seatTypePrio;
    struct TrainPrioSetting trainPrio;
    struct TicketSetting ticketSetting;
    // 快速提交：开新一轮时跳过 checkUser 直接 submitOrderRequest，
    // 后续流程跳过 getQueueCount 直接确认订单。省两次 RTT，
    // 代价是少了登录态预检与实时余票/排队信息。
    bool fastSubmit = false;
    bool autoFrozenTrain = true;
    bool fixedTimeGrab = false;
    // 定时抢票优化：按平均时延 RTT 的 1/2 或 1/4 提前启动首轮查询。
    enum GRABTIMEOPTIMIZEE fixedTimeOptimize = EGRABTIMEOPTIMIZENONE;
    bool acceptNewTrain = false;
    bool isStudent = false;
    bool queryMidStation = false;
    // 静音车厢席位偏好：默认不表态（下单时提交 is_jy=0，由系统自行分配席位）。
    enum SILENTCARMODEE silentCarMode = ESILENTCARNONE;
    int frozenSeconds = 120;
    QString grabTicketDate = QStringLiteral("0");
    int grabTicketHour = 0;
    int grabTicketMinute = 0;
    int grabTicketSecond = 0;
    enum GRABTICKETMODEE grabMode = ESHORTINTERVAL;
    int grabIntervalSeconds = 3;
    int newTrainStartHour = 0;
    int newTrainEndHour = 24;
};

#endif // CORE_DOMAIN_GRAB_SETTING_H
