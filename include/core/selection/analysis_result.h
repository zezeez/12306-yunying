#ifndef CORE_SELECTION_ANALYSIS_RESULT_H
#define CORE_SELECTION_ANALYSIS_RESULT_H

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/domain/candidate_info.h"
#include "core/domain/ticket_count.h"
#include "core/domain/train_identify_key.h"
#include "core/protocol/train_row_fields.h"
#include "core/selection/ticket_matrix_data.h"

// 车次/席别选择算法的输出类型。
//
// 过去这些结果散在三类地方：返回值（车次下标）、输出参数（提交串、席别向量、
// 给人看的消息串）、以及 Analysis 类的私有成员（余票矩阵）。调用方要同时
// 准备一堆出参、还要记得初始化矩阵，才能知道"选到了什么"。消息串尤其麻烦：
// 它把"计算结果"和"给用户看的措辞"混进了同一个调用——措辞是展示层的责任，
// 却写死在算法里，改一个字要动 core。
//
// 现在算法只产出事实：车次、余票矩阵、席别分配、提交串、失败原因，
// 外加一串结构化事件（AnalysisEvent）。措辞由 app 层按事件翻译成界面文案。
namespace core {
namespace analysis {

// 车次挑选规则。
enum class TrainRule
{
    SufficientTicket,   // 余票充足的车次优先
    SelectedOrder,      // 按用户勾选的顺序
    ShortestTravel,     // 行程时间最短
    EarliestDeparture,  // 发车时间最早
};

// 席别挑选规则。
enum class SeatRule
{
    SufficientFirst,         // 余票充足的席别优先
    SelectedOrder,           // 按用户勾选的顺序
    CheapestWhenSufficient,  // 余票充足时价格低的席别优先
    CheapestFirst,           // 价格低的席别优先
    MostExpensiveFirst,      // 价格高的席别优先
};

// 没选出可提交内容的原因。
enum class FailureReason
{
    None,
    NoTrainMatched,      // 没有车次满足筛选条件
    TrainNotFound,       // 指定的车次号没有命中
    NotEnoughTicket,     // 余票不足以覆盖全部乘车人（且未开启余票不足提交）
    NoSeatBookable,      // 选中的席别在该车次上都没有票
    UnsupportedSeatType, // 席别没有对应的提交码
    StudentSeatNotAllowed, // 学生票模式选中了官网不允许的席别（如商务座）
    TooManyPassengers,   // 超过单笔订单人数上限（initDc maxTicketNum）
    PassengerIdentityMismatch, // picks 非空但乘车人身份匹配失败，无法生成提交串
};

// 选中的一个席别：这一格是哪个席别、有多少票、这次为提交取了几张。
struct SeatPick
{
    int column = -1;      // 余票矩阵列号
    QString name;         // 席别名
    int ticketCount = core::TicketCount::kSoldOut; // 该席别余票；kPlenty 表示“有”（充足）
    int taken = 0;        // 本次为提交取用的张数
};

// 分析过程中产生的一个事实。
//
// 它只说"发生了什么"，不说"该怎么跟用户说"：界面文案由 app 层按 kind
// 翻译。app 想知道"按哪条规则选的"就读 rule 字段，想知道"选了哪个席别、
// 几张"就读 seatName/ticketCount/taken。
struct AnalysisEvent
{
    enum class Kind
    {
        TrainRuleApplied,       // 采用了哪条车次规则
        TrainSelected,          // 选中了车次
        SeatRuleApplied,        // 采用了哪条席别规则
        SeatPicked,             // 取用了某个席别的票
        SeatTakesInsufficient,  // 席别余票不足，按设置继续提交
        SeatTypeUnsupported,    // 席别没有提交码
        SeatTypeNotAllowed,     // 学生票模式不允许的席别，整条跳过
        SubmitInfoGenerated,    // 提交串已生成
        CandidateSeatSkipped,   // 该席别候补订单过多，跳过
        PassengerIdentityAmbiguous, // P1-6：乘客无法唯一匹配（同名/缺资料），整条跳过
        PassengerTypeNotAllowed,    // 学生票查询只允许学生身份乘车人，非学生整条跳过
        PassengerLimitExceeded,     // 单笔订单乘车人超过 initDc maxTicketNum
    };

    Kind kind = Kind::TrainRuleApplied;
    TrainRule trainRule = TrainRule::SufficientTicket;
    SeatRule seatRule = SeatRule::SufficientFirst;
    int seatColumn = -1;  // 余票矩阵列号
    QString seatName;     // 席别名
    QString detail;       // 附加上下文（如无法唯一匹配的乘客身份串）
    int ticketCount = core::TicketCount::kSoldOut; // 余票；kPlenty 表示充足
    int taken = 0;        // 实际取用张数
    QString trainCode;    // 车次号
};

// 选中的车次。
struct SelectedTrain
{
    bool valid = false;
    int index = -1;           // 在输入快照里的下标
    core::TrainRowFields row; // 原始车次行
    core::TrainIdentifyKey label; // 车次身份（结构化选择键）
    QString startStation;     // 始发站
    QString endStation;       // 终点站
    QString fromStation;      // 出发站
    QString toStation;        // 到达站
};

// 提交订单要用的三样东西。
struct SubmitInfo
{
    QString submitTicketInfo;       // 新版提交串
    QString oldPassengerTicketInfo; // 旧版提交串
    QVector<QPair<QString, QChar>> seatTypes; // 乘车人姓名 → 席别提交码
    QStringList unsupportedSeatTypes;         // 没有提交码、被跳过的席别名
};

// 一次分析的完整结果。
struct AnalysisResult
{
    // 车次
    SelectedTrain train;
    // 余票矩阵：[车次下标][余票矩阵列号] → 余票数（见 core::TicketCount）
    TicketMatrix ticketMatrix;
    // 席别分配
    QVector<SeatPick> seatPicks;
    // 提交串
    SubmitInfo submit;
    // 为什么没选出可提交的内容
    FailureReason failure = FailureReason::None;
    // 实际用的规则
    TrainRule trainRule = TrainRule::SufficientTicket;
    SeatRule seatRule = SeatRule::SufficientFirst;
    // 事实序列：app 层据此拼界面文案
    QVector<AnalysisEvent> events;

    // 命名与 TrainNoDialog::hasTrain() 刻意错开：界面层禁止出现对话框方法名，
    // 这里的访问器若也叫 hasTrain()，静态门禁分不清二者，会逼着人放宽规则。
    bool hasSelectedTrain() const { return train.valid; }
    // 唯一结论出口：选到车、无失败原因、且提交串与选座/匹配数一致才算成功。
    bool ok() const { return failure == FailureReason::None && train.valid; }
};

// 候补分析的结果。
struct CandidateResult
{
    bool hasCandidate = false;
    CandidateDateInfo candidateInfo;
    // 本轮发现、此前没见过的候补席别提交码
    QVector<QChar> discoveredSeatTypes;
    QVector<AnalysisEvent> events;
};

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_ANALYSIS_RESULT_H
