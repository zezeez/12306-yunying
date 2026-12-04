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

    // 本轮是否"选了乘车人"——12306 下单请求里的 whatsSelect 参数。
    //
    // 这个值以前来自 GrabTicketSetting 里的 selectedPassenger /
    // selectedDjPassenger 两个死字段：它们全仓从来没人写，whatsSelect() 却
    // 照着读，于是"账号里有受让人"时判断恒为 false，下单参数不反映真实选择。
    //
    // 现在由本轮冻结的命令自己回答：提交串里有乘车人，才算选了乘车人。
    // 命令是界面投递、网络线程一次冻结的，所以这个值和本轮其余事实同源，
    // 不会被下一份查询回包改掉。
    bool whatsSelect() const { return !draft.submitSeatType.isEmpty(); }
};

// 一轮下单的服务端运行期凭据。由 initDc 回包产生，后续 checkOrderInfo /
// getQueueCount / confirm* / queryOrderWaitTime 只读它；与 SubmitCommand 一起
// 构成「一次订单轮次」的完整数据：command 是界面冻结的输入，runtime 是本轮
// 服务端给出的 token，二者都归 orderContext 所有，Begin 时整体替换。
// 以前这些字段放在 SessionData::submitTicketInfo 里，被订单/候补/支付/查票
// 四个域同时读写；现在只在本流程内流转，跨域要 token 走显式传递。
struct SubmitRuntime {
    QString repeatSubmitToken;
    QString purposeCodes;
    QString trainLocation;
    QString keyCheckIsChange;
    QString leftTicketStr;
    bool isAsync = false;
    bool submitSuccess = false;

    bool hasRequiredTokens() const
    {
        return !repeatSubmitToken.isEmpty() && !purposeCodes.isEmpty() &&
               !trainLocation.isEmpty() && !leftTicketStr.isEmpty();
    }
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
