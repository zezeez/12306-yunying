#ifndef CORE_ORDERFLOW_SUBMIT_COMMAND_H
#define CORE_ORDERFLOW_SUBMIT_COMMAND_H

#include "core/domain/submit_draft.h"

#include <QChar>
#include <QString>

#include <optional>

namespace core::orderflow {

// 「查询结果 → 选择 → 提交」这一条命令的不可变载荷。
// 以前的流程是三个独立 lambda：prepareSubmit 写共享 SessionData、setSeatSelectionSnapshot
// 写共享 GrabSelection、checkUser 启动状态机。三步之间存在窗口，抢票定时器 1-3 秒的
// 下一份回包可以插进来覆盖草稿并二次启动流程。现在三者合成一份快照，一次冻结。
struct SubmitCommand {
    SubmitTicketDraft draft;
    QChar seatType;
    QString seats;
    int bedLow = 0;
    int bedMiddle = 0;
    int bedHigh = 0;
};

// 在网络线程执行命令时调用：先判断 isBusy()，忙时整条命令丢弃（nullopt），
// 闲时把入参收进一份快照返回。检查与冻结发生在同一次调用里，期间没有其它命令
// 能插进来，所以「流程在跑」与「草稿被换掉」不可能同时成立。
// 入参都是 Qt 值类型（implicit sharing + copy-on-write），入参之后被改写也不会
// 影响快照；调用方拿到的 shared_ptr<const SubmitCommand> 进一步保证只读。
template <typename IsBusy>
std::optional<SubmitCommand> freezeSubmitCommand(IsBusy isBusy,
                                                 const SubmitTicketDraft &draft,
                                                 QChar seatType, const QString &seats,
                                                 int bedLow, int bedMiddle, int bedHigh)
{
    if (isBusy()) {
        return std::nullopt;
    }
    SubmitCommand snapshot;
    snapshot.draft = draft;
    snapshot.seatType = seatType;
    snapshot.seats = seats;
    snapshot.bedLow = bedLow;
    snapshot.bedMiddle = bedMiddle;
    snapshot.bedHigh = bedHigh;
    return snapshot;
}

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_SUBMIT_COMMAND_H
