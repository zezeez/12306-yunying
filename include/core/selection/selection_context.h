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

namespace core {

// 车次/席别选择算法的全部外部输入。
//
// 以前这段选择逻辑直接读界面对话框、全局配置与网络单例，
// 导致纯业务逻辑无法脱离 GUI 与网络栈单独测试。现在由调用方把当时
// 的选择结果与配置快照拷进来，core 不再反向依赖 app。
//
// 线程约束：结构本身没有线程语义，只能在其构造线程里使用。它携带的
// std::function（isTrainFrozen / formatOutput）可能捕获界面对象，
// 因此不要把它塞进 NetworkExecutor::post() 的闭包发给网络线程。
struct SelectionContext
{
    // 用户已选的席别名称（顺序即界面顺序）
    QList<QString> seatTypes;
    // 已选车次：描述串（core::trainLabel）集合与有序列表
    QSet<QString> selectedTrainSet;
    QList<QString> selectedTrainList;
    // 已选乘车人姓名；allPassengers 是登录后拉到的完整乘车人资料
    QStringList passengers;
    QVector<Passenger> allPassengers;

    // 配置快照
    GrabTicketSetting grabSetting;
    CandidateSetting candidateSetting;

    // 冻结车次判断（由 app 层注入，内部查 SessionData 的冻结表）
    std::function<bool(const QString &trainLabel)> isTrainFrozen;
    // 日志输出（界面写到主窗口日志窗口，测试可收集到列表）
    std::function<void(const QString &)> log;
    // 候选订单涉及的席别代码，由 app 层写进 SessionData::candidateInfo::allSeatType
    std::function<void(QChar)> addCandidateSeatType;

    bool trainFrozen(const QString &trainLabel) const
    {
        return isTrainFrozen && isTrainFrozen(trainLabel);
    }

    void logOutput(const QString &message) const
    {
        if (log) {
            log(message);
        }
    }

    void recordCandidateSeatType(QChar code) const
    {
        if (addCandidateSeatType) {
            addCandidateSeatType(code);
        }
    }
};

// 车次发车时间是否落在“优先时间段”内。
// 等价于原先 ConfigData::isTimeInRange，但只依赖配置快照，便于在 core 内测试。
bool timeInRange(const TrainPrioSetting &prio, int hour, int minute);

}  // namespace core

#endif  // CORE_ANALYSIS_SELECTION_CONTEXT_H
