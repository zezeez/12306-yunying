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
// 以前这里挂着 selectedPassenger / selectedDjPassenger / seatTypeCode 三个字段，
// 全仓从来没人写它们，whatsSelect() 却照着读——于是"账号里有受让人"时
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
    // M28：与抢票页默认增开列车时段 0-24 点保持一致（原默认 1 导致只接受 00-01 点增开车）。
    int extraCandidateEndHour = 24;
};

struct GrabTicketSetting {
    struct SeatTypePrioSetting seatTypePrio;
    struct TrainPrioSetting trainPrio;
    struct TicketSetting ticketSetting;
    bool autoFrozenTrain = true;
    bool fixedTimeGrab = false;
    bool acceptNewTrain = false;
    bool isStudent = false;
    bool queryMidStation = false;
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
