#ifndef CORE_ANALYSIS_SELECTION_CONTEXT_H
#define CORE_ANALYSIS_SELECTION_CONTEXT_H

#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/domain/grab_setting.h"
#include "core/domain/passenger.h"
#include "core/domain/train_identify_key.h"
#include "core/selection/seat_choice.h"

namespace core {

// 车次/席别选择算法的全部外部输入。
//
// 以前这段选择逻辑直接读界面对话框、全局配置与网络单例，
// 导致纯业务逻辑无法脱离 GUI 与网络栈单独测试。现在由调用方把当时
// 的选择结果与配置快照拷进来，core 不再反向依赖 app。
//
// 注意这里没有任何"给用户看的消息"通道：算法只产出事实（core::analysis
// 里的 AnalysisResult 与 AnalysisEvent），措辞由 app 层翻译。过去的
// log 回调正是把措辞写死在 core 的入口，已经删除。
//
// 这份上下文是纯值快照：只有数据，没有回调。冻结车次以结构化身份集合传入，
// 候补发现的席别只通过 CandidateResult::discoveredSeatTypes 返回，由调用方
// 在分析结束后统一提交。旧版的两个 std::function（isTrainFrozen /
// addCandidateSeatType）会让同一份快照分析结果随外部状态变化，且可能捕获
// UI 对象跨线程投递，已一并移除。
struct SelectionContext
{
    // 用户已选的席别名称（顺序即界面顺序）
    QList<QString> seatTypes;
    // 已选车次：结构化身份（core::TrainIdentifyKey）的集合与有序列表。
    // 键是值对象而不是拼出来的串，界面与算法比的是同一组字段。
    QSet<TrainIdentifyKey> selectedTrainSet;
    QList<TrainIdentifyKey> selectedTrainList;
    // 已选乘车人：结构化身份，顺序即提交顺序。判等走 Passenger::operator==
    // （姓名 + 证件号 + 票种），同名成人/学生是两条独立记录。
    QList<Passenger> passengerItems;
    // 展示串视图，只给摘要/日志/旧调用方看；算法不据此判断"是谁"。
    QStringList passengers;
    // 登录后拉到的完整乘车人资料（网络线程权威），按值填进快照。
    QVector<Passenger> allPassengers;

    // 配置快照
    GrabTicketSetting grabSetting;
    CandidateSetting candidateSetting;
    // 乘车日期快照：学生票窗口判定要用（orderflow/submit_formatter 只读它）。
    QString tourDate;

    // 冻结车次快照：调用方在分析开始前从自己的冻结表拷出一份值集合。
    // 算法只读它，不回写、不查询外部状态。
    QSet<TrainIdentifyKey> frozenTrains;

    // 收敛：下单/候补/补查命令所需的界面选择，在查询发起时冻结进来。
    // 网络线程据此直接组装命令，不再回 GUI 读选座与车次号映射。
    QMap<QChar, core::SeatChoice> seatChoices;   // 席别码 → 选座/铺
    QMap<QString, QString> trainNoMap;           // 车次号 → 12306 内部编号

    bool trainFrozen(const TrainIdentifyKey &trainKey) const
    {
        return frozenTrains.contains(trainKey);
    }

    // 选中人数以结构化身份为准；展示串不计入，避免两处来源打架。
    int selectedPassengerCount() const { return passengerItems.size(); }
};

// 车次发车时间是否落在“优先时间段”内（core::timeInRange）的声明随车次挑选
// 单元一起搬到 core/selection/train_selector.h——它只服务于车次挑选的偏好
// 条件，放在输入结构旁边会让人以为它是上下文的一部分。这里不包含该头：
// 它反过来依赖 selection_context.h，互相包含会把定义顺序搅乱。

}  // namespace core

#endif  // CORE_ANALYSIS_SELECTION_CONTEXT_H
