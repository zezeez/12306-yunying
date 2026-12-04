#ifndef CORE_ANALYSIS_SELECTION_CONTEXT_H
#define CORE_ANALYSIS_SELECTION_CONTEXT_H

#include <functional>

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/domain/grab_setting.h"
#include "core/domain/passenger.h"
#include "core/domain/train_identify_key.h"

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
// 线程约束：结构本身没有线程语义，只能在其构造线程里使用。它携带的
// std::function（isTrainFrozen）可能捕获界面对象，
// 因此不要把它塞进 NetworkExecutor::post() 的闭包发给网络线程。
struct SelectionContext
{
    // 用户已选的席别名称（顺序即界面顺序）
    QList<QString> seatTypes;
    // 已选车次：结构化身份（core::TrainIdentifyKey）的集合与有序列表。
    // 键是值对象而不是拼出来的串，界面与算法比的是同一组字段。
    QSet<TrainIdentifyKey> selectedTrainSet;
    QList<TrainIdentifyKey> selectedTrainList;
    // 已选乘车人姓名；allPassengers 是登录后拉到的完整乘车人资料
    QStringList passengers;
    QVector<Passenger> allPassengers;

    // 配置快照
    GrabTicketSetting grabSetting;
    CandidateSetting candidateSetting;

    // 冻结车次判断（由 app 层注入，内部查 SessionData 的冻结表）
    std::function<bool(const TrainIdentifyKey &trainKey)> isTrainFrozen;
    // 候选订单涉及的席别代码，由 app 层写进 SessionData::candidateInfo::allSeatType
    std::function<void(QChar)> addCandidateSeatType;

    bool trainFrozen(const TrainIdentifyKey &trainKey) const
    {
        return isTrainFrozen && isTrainFrozen(trainKey);
    }

    void recordCandidateSeatType(QChar code) const
    {
        if (addCandidateSeatType) {
            addCandidateSeatType(code);
        }
    }
};

// 车次发车时间是否落在“优先时间段”内（core::timeInRange）的声明随车次挑选
// 单元一起搬到 core/selection/train_selector.h——它只服务于车次挑选的偏好
// 条件，放在输入结构旁边会让人以为它是上下文的一部分。这里不包含该头：
// 它反过来依赖 selection_context.h，互相包含会把定义顺序搅乱。

}  // namespace core

#endif  // CORE_ANALYSIS_SELECTION_CONTEXT_H
